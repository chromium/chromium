// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_keyed_service_proto_wrapper.h"

#include <stdint.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/tab_observation_controller.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/execute_js_tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {

class ActorKeyedServiceProtoWrapperTest : public testing::Test {
 public:
  ActorKeyedServiceProtoWrapperTest()
      : profile_(TestingProfile::Builder().Build()),
        actor_service_(ActorKeyedService::Get(profile_.get())),
        wrapper_(actor_service_) {}
  ~ActorKeyedServiceProtoWrapperTest() override = default;

 protected:
  TaskId CreateTask() {
    return actor_service_->CreateTask(
        TaskSourceInfo(TaskSourceInfo::Client::kTest, "test_session"),
        GetNullEnterprisePolicyChecker());
  }

  static optimization_guide::proto::ActionsResult BuildActionsResult(
      base::TimeTicks start_time,
      const std::vector<ToolResultWithLatencyInfo>& action_results,
      ObservationResult& observation_result) {
    return ActorKeyedServiceProtoWrapper::BuildActionsResult(
        start_time, action_results, observation_result);
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<ActorKeyedService> actor_service_;
  ActorKeyedServiceProtoWrapper wrapper_;
};

namespace {

TEST_F(ActorKeyedServiceProtoWrapperTest, PerformActionsRejectsUnknownTask) {
  optimization_guide::proto::Actions unknown_actions;
  unknown_actions.set_task_id(9999);
  unknown_actions.add_actions()->mutable_wait()->set_wait_time_ms(0);

  base::test::TestFuture<optimization_guide::proto::ActionsResult>
      unknown_future;
  wrapper_.PerformActions(unknown_actions, unknown_future.GetCallback());
  EXPECT_EQ(unknown_future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsRejectsInvalidActionArguments) {
  TaskId task_id = CreateTask();

  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.add_actions()->mutable_click()->set_tab_id(1);

  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(actions, future.GetCallback());

  const auto& result = future.Get();
  EXPECT_EQ(result.action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kClickMissingTarget));
  ASSERT_TRUE(result.has_index_of_failed_action());
  EXPECT_EQ(result.index_of_failed_action(), 0);
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsRunsWaitActionAndBuildsResult) {
  TaskId task_id = CreateTask();

  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.add_actions()->mutable_wait()->set_wait_time_ms(0);

  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(actions, future.GetCallback());

  const auto& result = future.Get();
  EXPECT_EQ(result.action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_FALSE(result.has_index_of_failed_action());
  EXPECT_GE(result.latency_information().latency_steps_size(), 1);
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsRunsOnActionsAcceptedForAcceptedActions) {
  TaskId task_id = CreateTask();

  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.add_actions()->mutable_wait()->set_wait_time_ms(0);

  base::test::TestFuture<void> accepted;
  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(actions, accepted.GetCallback(),
                          future.GetCallback());

  EXPECT_EQ(future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_TRUE(accepted.IsReady());
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsDoesNotRunOnActionsAcceptedForRejectedActions) {
  // Unknown task.
  optimization_guide::proto::Actions unknown_task_actions;
  unknown_task_actions.set_task_id(9999);
  unknown_task_actions.add_actions()->mutable_wait()->set_wait_time_ms(0);
  base::test::TestFuture<optimization_guide::proto::ActionsResult>
      unknown_task_future;
  wrapper_.PerformActions(unknown_task_actions,
                          base::MakeExpectedNotRunClosure(FROM_HERE),
                          unknown_task_future.GetCallback());
  EXPECT_EQ(unknown_task_future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));

  // Actions that fail to convert.
  optimization_guide::proto::Actions invalid_actions;
  invalid_actions.set_task_id(CreateTask().value());
  invalid_actions.add_actions()->mutable_click()->set_tab_id(1);
  base::test::TestFuture<optimization_guide::proto::ActionsResult>
      invalid_actions_future;
  wrapper_.PerformActions(invalid_actions,
                          base::MakeExpectedNotRunClosure(FROM_HERE),
                          invalid_actions_future.GetCallback());
  EXPECT_EQ(invalid_actions_future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kClickMissingTarget));
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       CollectObservationsRejectsUnknownAndObservesActiveTask) {
  base::test::TestFuture<optimization_guide::proto::ActionsResult>
      unknown_future;
  wrapper_.CollectObservations(TaskId(9999),
                               /*skip_async_observation_information=*/false,
                               unknown_future.GetCallback());
  EXPECT_EQ(unknown_future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));

  TaskId task_id = CreateTask();
  base::test::TestFuture<optimization_guide::proto::ActionsResult>
      active_future;
  wrapper_.CollectObservations(task_id,
                               /*skip_async_observation_information=*/false,
                               active_future.GetCallback());
  EXPECT_EQ(active_future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       BuildActionsResultPopulatesObservationsAndLatencies) {
  base::TimeTicks start_time = base::TimeTicks::Now();
  mojom::ActionResultPtr ok_result =
      MakeOkResultWithMessage(/*requires_page_stabilization=*/true, "done");
  ok_result->execution_end_time = start_time + base::Milliseconds(25);

  std::vector<ToolResultWithLatencyInfo> action_results;
  action_results.emplace_back(start_time + base::Milliseconds(5),
                              start_time + base::Milliseconds(40),
                              std::move(ok_result));

  ObservationResult observation_result;
  optimization_guide::proto::TabObservation tab_obs;
  tab_obs.set_id(77);
  tab_obs.set_result(
      optimization_guide::proto::TabObservation::TAB_OBSERVATION_OK);
  tab_obs.mutable_annotated_page_content()
      ->mutable_main_frame_data()
      ->set_title("apc");
  tab_obs.set_screenshot("png_bytes");
  observation_result.tab_observations.push_back(std::move(tab_obs));

  optimization_guide::proto::WindowObservation win_obs;
  win_obs.set_id(11);
  win_obs.set_active(true);
  win_obs.set_activated_tab_id(77);
  observation_result.window_observations.push_back(std::move(win_obs));

  optimization_guide::proto::ActionsResult_LatencyInformation_LatencyStep
      apc_step;
  apc_step.set_latency_start_ms(40);
  apc_step.set_latency_stop_ms(55);
  apc_step.mutable_annotated_page_content()->set_id(77);
  observation_result.latency_steps.push_back(std::move(apc_step));

  optimization_guide::proto::ActionsResult result =
      BuildActionsResult(start_time, action_results, observation_result);

  EXPECT_EQ(result.action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_FALSE(result.has_index_of_failed_action());
  ASSERT_EQ(result.extra_information_size(), 1);
  EXPECT_EQ(result.extra_information(0), "done");
  ASSERT_EQ(result.tabs_size(), 1);
  EXPECT_EQ(result.tabs(0).id(), 77);
  EXPECT_EQ(result.tabs(0).annotated_page_content().main_frame_data().title(),
            "apc");
  EXPECT_EQ(result.tabs(0).screenshot(), "png_bytes");
  ASSERT_EQ(result.windows_size(), 1);
  EXPECT_EQ(result.windows(0).id(), 11);
  ASSERT_EQ(result.latency_information().latency_steps_size(), 3);
  EXPECT_EQ(result.latency_information().latency_steps(0).latency_start_ms(),
            5);
  EXPECT_EQ(result.latency_information().latency_steps(0).latency_stop_ms(),
            25);
  EXPECT_EQ(result.latency_information().latency_steps(1).latency_start_ms(),
            25);
  EXPECT_EQ(result.latency_information().latency_steps(1).latency_stop_ms(),
            40);
  EXPECT_EQ(result.latency_information().latency_steps(2).latency_start_ms(),
            40);
  EXPECT_EQ(result.latency_information().latency_steps(2).latency_stop_ms(),
            55);
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       BuildActionsResultPropagatesErrorDetails) {
  base::TimeTicks start_time = base::TimeTicks::Now();
  mojom::ActionResultPtr err_result =
      MakeResult(mojom::ActionResultCode::kTabWentAway,
                 /*requires_page_stabilization=*/false, "tab closed");
  err_result->execution_end_time = start_time + base::Milliseconds(10);

  std::vector<ToolResultWithLatencyInfo> action_results;
  action_results.emplace_back(start_time, start_time + base::Milliseconds(10),
                              std::move(err_result));

  ObservationResult observation_result;
  optimization_guide::proto::ActionsResult result =
      BuildActionsResult(start_time, action_results, observation_result);

  EXPECT_EQ(result.action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kTabWentAway));
  EXPECT_EQ(result.index_of_failed_action(), 0);
  EXPECT_EQ(result.error_message(), "tab closed");
  ASSERT_EQ(result.extra_information_size(), 1);
  EXPECT_TRUE(result.extra_information(0).empty());
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       BuildActionsResultPropagatesJavaScriptDialogs) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  base::TimeTicks start_time = base::TimeTicks::Now();
  mojom::ActionResultPtr ok_result = MakeOkResult();
  ok_result->execute_js_response =
      mojom::ExecuteJsResponse::New("null", /*truncated=*/false,
                                    /*js_error_message=*/std::nullopt,
                                    /*console_logs=*/"");

  mojom::ActionResultPtr err_result =
      MakeResult(mojom::ActionResultCode::kExecuteJsScriptFailed,
                 /*requires_page_stabilization=*/false, "boom");
  err_result->execute_js_response = mojom::ExecuteJsResponse::New(
      /*result=*/"", /*truncated=*/false, "Error: boom",
      /*console_logs=*/"");

  mojom::ActionResultPtr click_result = MakeOkResult();

  mojom::ActionResultPtr nav_err_result =
      MakeResult(mojom::ActionResultCode::kExecuteJsNavigated,
                 /*requires_page_stabilization=*/false, "navigated");

  std::vector<ToolResultWithLatencyInfo> action_results;
  action_results.emplace_back(
      start_time, start_time + base::Milliseconds(5), std::move(ok_result),
      ExecuteJsToolRequest::kName,
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kAlert, "Waitlist confirmed"},
      });
  action_results.emplace_back(
      start_time + base::Milliseconds(5), start_time + base::Milliseconds(10),
      std::move(click_result), ClickToolRequest::kName,
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kAlert, "click dialog ignored"},
      });
  action_results.emplace_back(
      start_time + base::Milliseconds(10), start_time + base::Milliseconds(15),
      std::move(err_result), ExecuteJsToolRequest::kName,
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kConfirm, "Proceed?"},
      });

  ObservationResult observation_result;
  optimization_guide::proto::ActionsResult result =
      BuildActionsResult(start_time, action_results, observation_result);

  ASSERT_EQ(result.execute_js_results_size(), 2);
  EXPECT_EQ(result.execute_js_results(0).index_of_execute_js_action(), 0);
  ASSERT_EQ(result.execute_js_results(0).javascript_dialogs_size(), 1);
  EXPECT_EQ(result.execute_js_results(0).javascript_dialogs(0).type(),
            ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(result.execute_js_results(0).javascript_dialogs(0).dialog_message(),
            "Waitlist confirmed");

  EXPECT_EQ(result.execute_js_results(1).index_of_execute_js_action(), 2);
  EXPECT_EQ(result.execute_js_results(1).js_error_message(), "Error: boom");
  ASSERT_EQ(result.execute_js_results(1).javascript_dialogs_size(), 1);
  EXPECT_EQ(result.execute_js_results(1).javascript_dialogs(0).type(),
            ProtoDialog::TYPE_CONFIRM);
  EXPECT_EQ(result.execute_js_results(1).javascript_dialogs(0).dialog_message(),
            "Proceed?");

  ASSERT_EQ(result.extra_information_size(), 3);
  EXPECT_TRUE(result.extra_information(0).empty());
  EXPECT_TRUE(result.extra_information(1).empty());
  EXPECT_TRUE(result.extra_information(2).empty());
  EXPECT_EQ(result.error_message(), "boom");

  // An ExecuteJS failure without an execute_js_response (e.g. due to
  // navigation) still propagates dialogs via `tool_name`.
  std::vector<ToolResultWithLatencyInfo> nav_results;
  nav_results.emplace_back(start_time, start_time + base::Milliseconds(5),
                           std::move(nav_err_result),
                           ExecuteJsToolRequest::kName,
                           std::vector<InterceptedJavaScriptDialog>{
                               {JavaScriptDialogType::kPrompt, "Before nav?"},
                           });
  ObservationResult nav_observation;
  optimization_guide::proto::ActionsResult nav_proto =
      BuildActionsResult(start_time, nav_results, nav_observation);

  ASSERT_EQ(nav_proto.execute_js_results_size(), 1);
  EXPECT_EQ(nav_proto.execute_js_results(0).index_of_execute_js_action(), 0);
  EXPECT_FALSE(nav_proto.execute_js_results(0).has_result());
  EXPECT_FALSE(nav_proto.execute_js_results(0).has_js_error_message());
  ASSERT_EQ(nav_proto.execute_js_results(0).javascript_dialogs_size(), 1);
  EXPECT_EQ(nav_proto.execute_js_results(0).javascript_dialogs(0).type(),
            ProtoDialog::TYPE_PROMPT);
  EXPECT_EQ(
      nav_proto.execute_js_results(0).javascript_dialogs(0).dialog_message(),
      "Before nav?");
}

std::vector<std::string> GetSkipAsyncObservationValues(
    const ActorJournalRecorder& recorder) {
  std::vector<std::string> values;
  for (const ActorJournalRecorder::Entry& entry :
       recorder.GetEntries("TabObservationController")) {
    auto it = entry.details.find("skip_async_observation_information");
    if (it != entry.details.end()) {
      values.push_back(it->second);
    }
  }
  return values;
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsObservationModeOverridesToCollectAll) {
  using Mode = ActorKeyedServiceProtoWrapper::PostActionObservationMode;

  ActorJournalRecorder recorder(actor_service_->GetJournal());
  TaskId task_id = CreateTask();

  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.set_skip_async_observation_collection(true);
  actions.add_actions()->mutable_wait()->set_wait_time_ms(0);

  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(
      actions, base::OnceClosure(),
      base::BindLambdaForTesting([]() { return Mode::kCollectAll; }),
      future.GetCallback());
  EXPECT_EQ(future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_EQ(GetSkipAsyncObservationValues(recorder),
            (std::vector<std::string>{"false"}));
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsObservationModeOverridesToSkipAsync) {
  using Mode = ActorKeyedServiceProtoWrapper::PostActionObservationMode;

  ActorJournalRecorder recorder(actor_service_->GetJournal());
  TaskId task_id = CreateTask();

  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.set_skip_async_observation_collection(false);
  actions.add_actions()->mutable_wait()->set_wait_time_ms(0);

  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(
      actions, base::OnceClosure(),
      base::BindLambdaForTesting([]() { return Mode::kSkipAsync; }),
      future.GetCallback());
  EXPECT_EQ(future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_EQ(GetSkipAsyncObservationValues(recorder),
            (std::vector<std::string>{"true"}));
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsObservationModeEvaluatedAfterActionsAccepted) {
  using Mode = ActorKeyedServiceProtoWrapper::PostActionObservationMode;

  ActorJournalRecorder recorder(actor_service_->GetJournal());
  TaskId task_id = CreateTask();

  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.set_skip_async_observation_collection(false);
  actions.add_actions()->mutable_wait()->set_wait_time_ms(0);

  bool accepted_called = false;
  bool callback_called_after_accept = false;
  Mode dynamic_mode = Mode::kCollectAll;
  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(
      actions, base::BindLambdaForTesting([&accepted_called, &dynamic_mode]() {
        accepted_called = true;
        dynamic_mode = Mode::kSkipAsync;
      }),
      base::BindLambdaForTesting(
          [&callback_called_after_accept, &accepted_called, &dynamic_mode]() {
            callback_called_after_accept = accepted_called;
            return dynamic_mode;
          }),
      future.GetCallback());

  EXPECT_EQ(future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_TRUE(accepted_called);
  EXPECT_TRUE(callback_called_after_accept);
  EXPECT_EQ(GetSkipAsyncObservationValues(recorder),
            (std::vector<std::string>{"true"}));
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsObservationModeSkipAllBypassesTabObservation) {
  using Mode = ActorKeyedServiceProtoWrapper::PostActionObservationMode;

  ActorJournalRecorder recorder(actor_service_->GetJournal());
  TaskId task_id = CreateTask();

  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.set_skip_async_observation_collection(false);
  actions.add_actions()->mutable_wait()->set_wait_time_ms(0);

  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(
      actions, base::OnceClosure(),
      base::BindLambdaForTesting([]() { return Mode::kSkipAll; }),
      future.GetCallback());
  EXPECT_EQ(future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_TRUE(recorder.GetEntries("TabObservationController").empty());
  EXPECT_FALSE(recorder.GetEntries("SkipTabObservation").empty());
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsObservationModeSkipAllPreservesFailingActionResult) {
  using Mode = ActorKeyedServiceProtoWrapper::PostActionObservationMode;

  ActorJournalRecorder recorder(actor_service_->GetJournal());
  TaskId task_id = CreateTask();

  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.add_actions()->mutable_wait()->set_wait_time_ms(0);
  actions.add_actions()->mutable_create_tab()->set_window_id(9999);

  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(
      actions, base::OnceClosure(),
      base::BindLambdaForTesting([]() { return Mode::kSkipAll; }),
      future.GetCallback());

  const auto& result = future.Get();
  EXPECT_EQ(result.action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kWindowWentAway));
  ASSERT_TRUE(result.has_index_of_failed_action());
  EXPECT_EQ(result.index_of_failed_action(), 1);
  EXPECT_TRUE(recorder.GetEntries("TabObservationController").empty());
  EXPECT_FALSE(recorder.GetEntries("SkipTabObservation").empty());
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsObservationModeNotCalledWhenTaskUnknown) {
  using Mode = ActorKeyedServiceProtoWrapper::PostActionObservationMode;

  optimization_guide::proto::Actions unknown_actions;
  unknown_actions.set_task_id(9999);
  unknown_actions.add_actions()->mutable_wait()->set_wait_time_ms(0);

  bool callback_called = false;
  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(unknown_actions, base::OnceClosure(),
                          base::BindLambdaForTesting([&callback_called]() {
                            callback_called = true;
                            return Mode::kCollectAll;
                          }),
                          future.GetCallback());

  EXPECT_EQ(future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));
  EXPECT_FALSE(callback_called);
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsObservationModeNotCalledWhenBatchEndsPaused) {
  using Mode = ActorKeyedServiceProtoWrapper::PostActionObservationMode;

  TaskId task_id = CreateTask();

  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.add_actions()->mutable_wait()->set_wait_time_ms(1000);

  bool callback_called = false;
  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(
      actions,
      base::BindLambdaForTesting([service = actor_service_, task_id]() {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(
                           [](ActorKeyedService* actor_service, TaskId id) {
                             if (ActorTask* task = actor_service->GetTask(id)) {
                               task->Pause(/*from_actor=*/true);
                             }
                           },
                           service, task_id));
      }),
      base::BindLambdaForTesting([&callback_called]() {
        callback_called = true;
        return Mode::kCollectAll;
      }),
      future.GetCallback());

  EXPECT_EQ(future.Get().action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kTaskPaused));
  EXPECT_FALSE(callback_called);
}

TEST_F(ActorKeyedServiceProtoWrapperTest,
       PerformActionsObservationModeNotCalledWhenWaitingOnUser) {
  using Mode = ActorKeyedServiceProtoWrapper::PostActionObservationMode;

  TaskId task_id = CreateTask();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->Interrupt(/*retain_user_control=*/false,
                  ActorTask::InterruptReason::kWaitingUserConfirmation);

  ActorJournalRecorder recorder(actor_service_->GetJournal());
  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  actions.add_actions()->mutable_wait()->set_wait_time_ms(0);

  bool callback_called = false;
  base::test::TestFuture<optimization_guide::proto::ActionsResult> future;
  wrapper_.PerformActions(actions, base::OnceClosure(),
                          base::BindLambdaForTesting([&callback_called]() {
                            callback_called = true;
                            return Mode::kCollectAll;
                          }),
                          future.GetCallback());

  const auto& result = future.Get();
  EXPECT_EQ(
      result.action_result(),
      static_cast<int32_t>(mojom::ActionResultCode::kInvalidTaskStateForAct));
  EXPECT_FALSE(result.has_index_of_failed_action());
  EXPECT_TRUE(result.tabs().empty());
  EXPECT_FALSE(callback_called);
  EXPECT_TRUE(recorder.GetEntries("TabObservationController").empty());
}

}  // namespace
}  // namespace actor
