// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Tests that server commands sent through the actuation transport show up in
// the task UI model. Each test sends real `proto::ServerToBrowserPayload`s to
// the handler that `ChromeActuationTransportHandlerFactory` creates, and checks
// the `TaskView`s that `ActorKeyedService::GetActorTaskUiModel()` lists.

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/task_ui/actor_task_client_ui_config.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/actor/transport/chrome_actuation_transport_handler_factory.h"
#include "chrome/browser/actor/transport/test_support/fake_transport_session.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/actor/core/task_id.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_handler.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using Control = ActorTaskUiModel::Control;
using Lifecycle = ActorTaskUiModel::Lifecycle;
using TaskView = ActorTaskUiModel::TaskView;

// Records the lifecycle of each `TaskView` the model reports, oldest first.
class TaskViewRecorder : public ActorTaskUiModel::Observer {
 public:
  // ActorTaskUiModel::Observer:
  void OnTaskUpdated(const TaskView& task) override {
    lifecycles_.push_back(task.lifecycle);
  }

  const std::vector<Lifecycle>& lifecycles() const { return lifecycles_; }

 private:
  std::vector<Lifecycle> lifecycles_;
};

class ActuationTaskUiModelTest : public testing::Test {
 public:
  ActuationTaskUiModelTest()
      : testing_profile_manager_(TestingBrowserProcess::GetGlobal()) {}
  ~ActuationTaskUiModelTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(testing_profile_manager_.SetUp());
    profile_ = testing_profile_manager_.CreateTestingProfile("profile");
    actor_keyed_service_ = ActorKeyedService::Get(profile_);
    ASSERT_TRUE(actor_keyed_service_);
    model_ = actor_keyed_service_->GetActorTaskUiModel();
    ASSERT_TRUE(model_);
    observation_.Observe(model_);
    factory_ = std::make_unique<ChromeActuationTransportHandlerFactory>(
        actor_keyed_service_);
    handler_ = factory_->OnNewSession(&session_);
    ASSERT_TRUE(handler_);
  }

  void TearDown() override {
    // The handler stops its tasks, which the model reports. The model is owned
    // by the service, requires observers to be gone at `Shutdown()`, and is
    // destroyed there.
    handler_.reset();
    observation_.Reset();
    model_ = nullptr;
    actor_keyed_service_->Shutdown();
    factory_.reset();
    actor_keyed_service_ = nullptr;
    profile_ = nullptr;
  }

 protected:
  // Sends `payload` from the server and returns the handler's reply, waiting
  // for it if the handler replies asynchronously, as it does for `ResumeTask`.
  const proto::BrowserToServerPayload& SendFromServer(
      proto::ServerToBrowserPayload payload) {
    static constexpr char kServerTaskId[] = "server-task-1";
    payload.set_task_id(kServerTaskId);
    payload.set_request_id(
        base::StrCat({"req_", base::NumberToString(++request_count_)}));
    const size_t sent_before = session_.sent_messages().size();
    handler_->OnMessage(stream_transport::PayloadType::kActuation,
                        payload.SerializeAsString());
    session_.WaitForSentMessages(sent_before + 1);
    EXPECT_EQ(session_.sent_messages().size(), sent_before + 1);
    const proto::BrowserToServerPayload& reply =
        session_.sent_messages().back();
    EXPECT_EQ(reply.request_id(), payload.request_id());
    return reply;
  }

  // Starts the server task and returns the actor task it created. The task
  // starts from a Gemini conversation, so its client allows every control.
  TaskId StartTask() {
    proto::ServerToBrowserPayload payload;
    payload.mutable_start_task()->set_task_title("Checkout");
    payload.mutable_start_task()
        ->mutable_conversation_context()
        ->mutable_gemini()
        ->set_conversation_id("conversation");
    const proto::BrowserToServerPayload& reply =
        SendFromServer(std::move(payload));
    EXPECT_EQ(reply.start_task().status(), proto::StartTaskResponse::STATUS_OK);
    const std::map<TaskId, const ActorTask*> active_tasks =
        actor_keyed_service_->GetActiveTasks();
    EXPECT_EQ(active_tasks.size(), 1u);
    return active_tasks.empty() ? TaskId() : active_tasks.begin()->first;
  }

  void PauseTask(proto::PauseTaskRequest::Reason reason) {
    proto::ServerToBrowserPayload payload;
    payload.mutable_pause_task()->set_reason(reason);
    EXPECT_EQ(SendFromServer(std::move(payload)).pause_task().status(),
              proto::PauseTaskResponse::STATUS_OK);
  }

  void ResumeTask() {
    proto::ServerToBrowserPayload payload;
    payload.mutable_resume_task();
    EXPECT_EQ(SendFromServer(std::move(payload)).resume_task().status(),
              proto::ResumeTaskResponse::STATUS_OK);
  }

  void StopTask(proto::StopTaskRequest::Reason reason) {
    proto::ServerToBrowserPayload payload;
    payload.mutable_stop_task()->set_reason(reason);
    EXPECT_EQ(SendFromServer(std::move(payload)).stop_task().status(),
              proto::StopTaskResponse::STATUS_OK);
  }

  // The only task the model lists.
  TaskView GetOnlyTask() const {
    std::vector<TaskView> tasks = model_->GetTasks();
    EXPECT_EQ(tasks.size(), 1u);
    return tasks.empty() ? TaskView() : tasks.front();
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager testing_profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  raw_ptr<ActorKeyedService> actor_keyed_service_ = nullptr;
  raw_ptr<ActorTaskUiModel> model_ = nullptr;
  TaskViewRecorder recorder_;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation_{&recorder_};
  std::unique_ptr<ChromeActuationTransportHandlerFactory> factory_;
  FakeTransportSession session_;
  std::unique_ptr<stream_transport::TransportHandler> handler_;
  int request_count_ = 0;
};

TEST_F(ActuationTaskUiModelTest, StartTaskListsStartingTask) {
  const TaskId task_id = StartTask();

  const TaskView task = GetOnlyTask();
  EXPECT_EQ(task.actor_task_id, task_id);
  EXPECT_EQ(task.title, "Checkout");
  EXPECT_EQ(task.caller_id, kGeminiClientId);
  EXPECT_EQ(task.lifecycle, Lifecycle::kStarting);
  EXPECT_FALSE(task.user_request.has_value());
  EXPECT_EQ(task.allowed_controls,
            ActorTaskUiModel::Controls({Control::kStop}));
}

struct PauseReasonCase {
  const char* name;
  proto::PauseTaskRequest::Reason reason;
  Lifecycle expected_lifecycle;
  std::optional<UserRequest> expected_user_request;
  ActorTaskUiModel::Controls expected_controls;
};

class ActuationTaskUiModelPauseTest
    : public ActuationTaskUiModelTest,
      public testing::WithParamInterface<PauseReasonCase> {};

// `YIELD_TO_USER` and `REASON_UNSPECIFIED` pause by the actor (handing the page
// to the user), `USER_REQUESTED` pauses by the user, and
// `AWAITING_USER_CONFIRMATION` interrupts for a confirmation without handing
// over page control.
TEST_P(ActuationTaskUiModelPauseTest, PauseReasonMapsToTaskView) {
  const PauseReasonCase& param = GetParam();
  StartTask();

  PauseTask(param.reason);

  const TaskView task = GetOnlyTask();
  EXPECT_EQ(task.lifecycle, param.expected_lifecycle);
  EXPECT_EQ(task.user_request, param.expected_user_request);
  EXPECT_EQ(task.allowed_controls, param.expected_controls);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ActuationTaskUiModelPauseTest,
    testing::Values(
        PauseReasonCase{
            "YieldToUser", proto::PauseTaskRequest::YIELD_TO_USER,
            Lifecycle::kNeedsUser,
            UserRequest{.kind = UserRequest::Kind::kActOnPage},
            ActorTaskUiModel::Controls({Control::kStop, Control::kResume})},
        PauseReasonCase{
            "ReasonUnspecified", proto::PauseTaskRequest::REASON_UNSPECIFIED,
            Lifecycle::kNeedsUser,
            UserRequest{.kind = UserRequest::Kind::kActOnPage},
            ActorTaskUiModel::Controls({Control::kStop, Control::kResume})},
        PauseReasonCase{"AwaitingUserConfirmation",
                        proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION,
                        Lifecycle::kNeedsUser,
                        UserRequest{.kind = UserRequest::Kind::kConfirmation},
                        ActorTaskUiModel::Controls({Control::kStop})},
        PauseReasonCase{
            "UserRequested", proto::PauseTaskRequest::USER_REQUESTED,
            Lifecycle::kPaused, std::nullopt,
            ActorTaskUiModel::Controls({Control::kStop, Control::kResume})}),
    [](const testing::TestParamInfo<PauseReasonCase>& info) {
      return std::string(info.param.name);
    });

// The adapter resumes a paused or confirmation-waiting task back to running.
TEST_F(ActuationTaskUiModelTest, ResumeAfterPauseReturnsToRunning) {
  StartTask();
  PauseTask(proto::PauseTaskRequest::YIELD_TO_USER);

  ResumeTask();

  const TaskView task = GetOnlyTask();
  EXPECT_EQ(task.lifecycle, Lifecycle::kRunning);
  EXPECT_FALSE(task.user_request.has_value());
}

TEST_F(ActuationTaskUiModelTest, ResumeAfterConfirmationPauseReturnsToRunning) {
  StartTask();
  PauseTask(proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);

  ResumeTask();

  const TaskView task = GetOnlyTask();
  EXPECT_EQ(task.lifecycle, Lifecycle::kRunning);
  EXPECT_FALSE(task.user_request.has_value());
}

// Finished tasks stay listed, with no controls.
TEST_F(ActuationTaskUiModelTest, UserCancelledStopKeepsCancelledTaskListed) {
  const TaskId task_id = StartTask();

  StopTask(proto::StopTaskRequest::USER_CANCELLED);

  EXPECT_TRUE(actor_keyed_service_->GetActiveTasks().empty());
  const TaskView task = GetOnlyTask();
  EXPECT_EQ(task.actor_task_id, task_id);
  EXPECT_EQ(task.lifecycle, Lifecycle::kCancelled);
  EXPECT_TRUE(task.allowed_controls.empty());
}

TEST_F(ActuationTaskUiModelTest, ObserverSeesEachServerCommand) {
  StartTask();
  PauseTask(proto::PauseTaskRequest::YIELD_TO_USER);
  ResumeTask();
  StopTask(proto::StopTaskRequest::USER_CANCELLED);

  EXPECT_EQ(
      recorder_.lifecycles(),
      std::vector<Lifecycle>({Lifecycle::kStarting, Lifecycle::kNeedsUser,
                              Lifecycle::kRunning, Lifecycle::kCancelled}));
}

TEST_F(ActuationTaskUiModelTest, SessionDisconnectStopsActiveTask) {
  const TaskId task_id = StartTask();

  // Simulating a transport session disconnect destroys the handler, which must
  // stop active tasks and clear controls in the UI model.
  handler_.reset();

  EXPECT_TRUE(actor_keyed_service_->GetActiveTasks().empty());
  const TaskView task = GetOnlyTask();
  EXPECT_EQ(task.actor_task_id, task_id);
  EXPECT_EQ(task.lifecycle, Lifecycle::kCancelled);
  EXPECT_TRUE(task.allowed_controls.empty());
}

TEST_F(ActuationTaskUiModelTest, MalformedAndUnknownFramesIgnored) {
  StartTask();
  const size_t sent_before = session_.sent_messages().size();

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      "not-a-valid-proto");

  proto::ServerToBrowserPayload empty_command;
  empty_command.set_task_id("server-task-1");
  empty_command.set_request_id("req_unknown_cmd");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      empty_command.SerializeAsString());

  EXPECT_EQ(session_.sent_messages().size(), sent_before);
  EXPECT_EQ(GetOnlyTask().lifecycle, Lifecycle::kStarting);
}

TEST_F(ActuationTaskUiModelTest,
       DuplicateStartTaskRejectedWithoutDuplicateUiTask) {
  StartTask();

  proto::ServerToBrowserPayload duplicate_start;
  duplicate_start.mutable_start_task()->set_task_title("Duplicate checkout");
  const proto::BrowserToServerPayload& reply =
      SendFromServer(std::move(duplicate_start));
  ASSERT_TRUE(reply.has_start_task());
  EXPECT_EQ(reply.start_task().status(),
            proto::StartTaskResponse::STATUS_DUPLICATE_TASK_ID);
  EXPECT_EQ(model_->GetTasks().size(), 1u);
}

}  // namespace
}  // namespace actor
