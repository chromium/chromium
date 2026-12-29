// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/shared/actor_task_list_handler.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/actor/task_ui/test/fake_actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor_task {
namespace {

using ::actor::ActorTaskUiModel;
using ::actor::FakeActorTaskUiModel;
using Control = ActorTaskUiModel::Control;
using Controls = ActorTaskUiModel::Controls;
using Lifecycle = ActorTaskUiModel::Lifecycle;
using TaskUiId = ActorTaskUiModel::TaskUiId;
using TaskView = ActorTaskUiModel::TaskView;

TaskView MakeTask(std::string title, Controls allowed_controls = {}) {
  TaskView task;
  task.title = std::move(title);
  task.lifecycle = Lifecycle::kRunning;
  task.allowed_controls = allowed_controls;
  return task;
}

// Records what the handler sends to the page in call order.
class FakeTaskListClient : public mojom::TaskListClient {
 public:
  enum class EventKind { kSnapshot, kUpdated, kRemoved };

  mojo::PendingRemote<mojom::TaskListClient> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }
  void FlushForTesting() { receiver_.FlushForTesting(); }

  const std::vector<EventKind>& events() const { return events_; }
  const std::vector<std::vector<mojom::TaskPtr>>& snapshots() const {
    return snapshots_;
  }
  const std::vector<mojom::TaskPtr>& updates() const { return updates_; }
  const std::vector<int32_t>& removed_ids() const { return removed_ids_; }

  // mojom::TaskListClient:
  void OnTasksSnapshot(std::vector<mojom::TaskPtr> tasks) override {
    events_.push_back(EventKind::kSnapshot);
    snapshots_.push_back(std::move(tasks));
  }
  void OnTaskUpdated(mojom::TaskPtr task) override {
    events_.push_back(EventKind::kUpdated);
    updates_.push_back(std::move(task));
  }
  void OnTaskRemoved(int32_t id) override {
    events_.push_back(EventKind::kRemoved);
    removed_ids_.push_back(id);
  }

 private:
  mojo::Receiver<mojom::TaskListClient> receiver_{this};
  std::vector<EventKind> events_;
  std::vector<std::vector<mojom::TaskPtr>> snapshots_;
  std::vector<mojom::TaskPtr> updates_;
  std::vector<int32_t> removed_ids_;
};

class ActorTaskListHandlerTest : public testing::Test {
 protected:
  void BindHandler() {
    handler_ = std::make_unique<ActorTaskListHandler>(
        model_, client_.BindNewPipeAndPassRemote(),
        handler_remote_.BindNewPipeAndPassReceiver());
  }

  base::test::TaskEnvironment task_environment_;
  FakeActorTaskUiModel model_;
  FakeTaskListClient client_;
  mojo::Remote<mojom::TaskListHandler> handler_remote_;
  std::unique_ptr<ActorTaskListHandler> handler_;
};

TEST_F(ActorTaskListHandlerTest, SendsInitialTasksSnapshotInModelOrder) {
  TaskView older = MakeTask("Older");
  older.start_time = base::Time::Now() - base::Minutes(1);
  model_.AddTask(std::move(older));
  TaskView newer = MakeTask("Newer");
  newer.start_time = base::Time::Now();
  model_.AddTask(std::move(newer));

  BindHandler();
  client_.FlushForTesting();

  ASSERT_EQ(client_.snapshots().size(), 1u);
  const std::vector<mojom::TaskPtr>& tasks = client_.snapshots()[0];
  const std::vector<TaskView> expected = model_.GetTasks();
  ASSERT_EQ(tasks.size(), expected.size());
  for (size_t i = 0; i < tasks.size(); ++i) {
    EXPECT_EQ(tasks[i]->id, expected[i].id.value());
    EXPECT_EQ(tasks[i]->title, expected[i].title);
  }
}

TEST_F(ActorTaskListHandlerTest, SendsSnapshotBeforeSubsequentUpdates) {
  const TaskUiId id = model_.AddTask(MakeTask("Book a flight"));

  BindHandler();
  model_.AppendWorklog(id, "Opened the airline site");
  client_.FlushForTesting();

  ASSERT_EQ(client_.events().size(), 2u);
  EXPECT_EQ(client_.events()[0], FakeTaskListClient::EventKind::kSnapshot);
  EXPECT_EQ(client_.events()[1], FakeTaskListClient::EventKind::kUpdated);
  ASSERT_EQ(client_.snapshots().size(), 1u);
  ASSERT_EQ(client_.snapshots()[0].size(), 1u);
  EXPECT_TRUE(client_.snapshots()[0][0]->worklog.empty());
  ASSERT_EQ(client_.updates().size(), 1u);
  ASSERT_EQ(client_.updates()[0]->worklog.size(), 1u);
  EXPECT_EQ(client_.updates()[0]->worklog[0]->text, "Opened the airline site");
}

TEST_F(ActorTaskListHandlerTest, SendsTaskUpdatesToClient) {
  BindHandler();
  const TaskUiId id = model_.AddTask(MakeTask("Book a flight"));
  model_.AppendWorklog(id, "Opened the airline site");
  client_.FlushForTesting();

  ASSERT_EQ(client_.updates().size(), 2u);
  EXPECT_EQ(client_.updates()[0]->id, id.value());
  EXPECT_EQ(client_.updates()[0]->title, "Book a flight");
  EXPECT_TRUE(client_.updates()[0]->worklog.empty());
  ASSERT_EQ(client_.updates()[1]->worklog.size(), 1u);
  EXPECT_EQ(client_.updates()[1]->worklog[0]->text, "Opened the airline site");
}

TEST_F(ActorTaskListHandlerTest, SendsTaskRemovalToClient) {
  BindHandler();
  const TaskUiId id = model_.AddTask(MakeTask("Book a flight"));
  model_.RemoveTask(id);
  client_.FlushForTesting();

  EXPECT_EQ(client_.removed_ids(), std::vector<int32_t>{id.value()});
}

TEST_F(ActorTaskListHandlerTest, PassesControlsToModel) {
  BindHandler();
  const TaskUiId id = model_.AddTask(MakeTask("Book a flight"));

  handler_remote_->Stop(id.value());
  handler_remote_->Pause(id.value());
  handler_remote_->TakeOver(id.value());
  handler_remote_->Resume(id.value());
  handler_remote_.FlushForTesting();

  EXPECT_EQ(model_.stop_call_count(id), 1);
  EXPECT_EQ(model_.pause_call_count(id), 1);
  EXPECT_EQ(model_.take_over_call_count(id), 1);
  EXPECT_EQ(model_.resume_call_count(id), 1);
}

TEST_F(ActorTaskListHandlerTest, PassesFocusTabToModel) {
  BindHandler();
  const TaskUiId running_id = model_.AddTask(MakeTask("Book a flight"));
  TaskView finished = MakeTask("Check order");
  finished.lifecycle = Lifecycle::kSucceeded;
  const TaskUiId finished_id = model_.AddTask(std::move(finished));

  handler_remote_->FocusTab(running_id.value());
  handler_remote_->FocusTab(finished_id.value());
  handler_remote_.FlushForTesting();

  EXPECT_EQ(model_.focus_tab_call_count(running_id), 1);
  EXPECT_EQ(model_.focus_tab_call_count(finished_id), 1);
}

TEST_F(ActorTaskListHandlerTest, PassesAnswerUserRequestToModel) {
  BindHandler();
  const TaskUiId id = model_.AddTask(MakeTask("Book a flight"));
  model_.SetUserRequest(id,
                        ActorTaskUiModel::UserRequest{
                            .kind = ActorTaskUiModel::UserRequest::Kind::kReply,
                            .message = "Which address?",
                            .options = {"Home", "Work"},
                            .allows_free_text = true,
                        },
                        Controls({Control::kStop}));
  client_.FlushForTesting();

  const ActorTaskUiModel::UserRequestId request_id =
      model_.GetTask(id)->user_request->id;
  ASSERT_FALSE(request_id.is_null());
  handler_remote_->AnswerUserRequest(
      id.value(),
      mojom::UserResponse::New(
          request_id.value(),
          mojom::UserResponseData::NewReply(mojom::ReplyResponse::New(
              mojom::ReplyPayload::NewReplyText("Leave at front desk")))));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !client_.updates().empty() &&
           client_.updates().back()->lifecycle == mojom::Lifecycle::kRunning;
  }));

  ASSERT_EQ(model_.answered_user_requests(id).size(), 1u);
  const auto& answer = model_.answered_user_requests(id)[0];
  EXPECT_EQ(answer.request_id, request_id);
  EXPECT_EQ(answer.action, ActorTaskUiModel::UserResponse::Action::kReply);
  EXPECT_FALSE(answer.selected_option_index.has_value());
  EXPECT_EQ(answer.reply_text, "Leave at front desk");
  EXPECT_FALSE(client_.updates().back()->user_request);
}

TEST_F(ActorTaskListHandlerTest, IgnoresMismatchedResponseKind) {
  BindHandler();
  const TaskUiId id = model_.AddTask(MakeTask("Sign in"));
  model_.SetUserRequest(
      id,
      ActorTaskUiModel::UserRequest{
          .kind = ActorTaskUiModel::UserRequest::Kind::kSignIn,
          .message = "Sign in to continue.",
      },
      Controls({Control::kStop}));
  client_.FlushForTesting();

  const ActorTaskUiModel::UserRequestId request_id =
      model_.GetTask(id)->user_request->id;
  ASSERT_FALSE(request_id.is_null());
  handler_remote_->AnswerUserRequest(
      id.value(), mojom::UserResponse::New(
                      request_id.value(),
                      mojom::UserResponseData::NewConfirmation(
                          mojom::ConfirmationResponse::New(
                              mojom::ApprovalPayload::New(std::nullopt)))));
  handler_remote_.FlushForTesting();
  EXPECT_TRUE(model_.answered_user_requests(id).empty());
}

TEST_F(ActorTaskListHandlerTest, RejectsOversizedReplyTextWithBadMessage) {
  BindHandler();
  const TaskUiId id = model_.AddTask(MakeTask("Book a flight"));
  model_.SetUserRequest(id,
                        ActorTaskUiModel::UserRequest{
                            .kind = ActorTaskUiModel::UserRequest::Kind::kReply,
                            .message = "Which address?",
                            .allows_free_text = true,
                        },
                        Controls({Control::kStop}));
  client_.FlushForTesting();

  const ActorTaskUiModel::UserRequestId request_id =
      model_.GetTask(id)->user_request->id;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_remote_->AnswerUserRequest(
      id.value(),
      mojom::UserResponse::New(
          request_id.value(),
          mojom::UserResponseData::NewReply(mojom::ReplyResponse::New(
              mojom::ReplyPayload::NewReplyText(std::string(
                  ActorTaskUiModel::kMaxUserReplyTextBytes + 1, 'a'))))));
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "ReplyPayload.reply_text exceeds byte limit");
  EXPECT_TRUE(model_.answered_user_requests(id).empty());
}

TEST_F(ActorTaskListHandlerTest, AcceptsMaxLengthReplyText) {
  BindHandler();
  const TaskUiId id = model_.AddTask(MakeTask("Book a flight"));
  model_.SetUserRequest(id,
                        ActorTaskUiModel::UserRequest{
                            .kind = ActorTaskUiModel::UserRequest::Kind::kReply,
                            .message = "Which address?",
                            .allows_free_text = true,
                        },
                        Controls({Control::kStop}));
  client_.FlushForTesting();

  const ActorTaskUiModel::UserRequestId request_id =
      model_.GetTask(id)->user_request->id;
  const std::string max_reply(ActorTaskUiModel::kMaxUserReplyTextBytes, 'a');
  handler_remote_->AnswerUserRequest(
      id.value(),
      mojom::UserResponse::New(
          request_id.value(),
          mojom::UserResponseData::NewReply(mojom::ReplyResponse::New(
              mojom::ReplyPayload::NewReplyText(max_reply)))));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !client_.updates().empty() &&
           client_.updates().back()->lifecycle == mojom::Lifecycle::kRunning;
  }));

  ASSERT_EQ(model_.answered_user_requests(id).size(), 1u);
  EXPECT_EQ(model_.answered_user_requests(id)[0].reply_text, max_reply);
}

TEST_F(ActorTaskListHandlerTest, DropsStaleAndPassiveAnswerUserRequest) {
  BindHandler();

  auto make_confirm = [](uint32_t request_id) {
    return mojom::UserResponse::New(
        request_id, mojom::UserResponseData::NewConfirmation(
                        mojom::ConfirmationResponse::New(
                            mojom::ApprovalPayload::New(std::nullopt))));
  };

  // Running task with no active user request.
  const TaskUiId running_id = model_.AddTask(MakeTask("Running"));
  // Unknown task ID.
  const TaskUiId unknown_id = TaskUiId::FromUnsafeValue(running_id.value() + 9);
  // Passive prompt (`id` is null / 0) owned by another surface.
  ActorTaskUiModel::TaskView passive_task = MakeTask("Passive");
  passive_task.lifecycle = ActorTaskUiModel::Lifecycle::kNeedsUser;
  passive_task.user_request = ActorTaskUiModel::UserRequest{
      .kind = ActorTaskUiModel::UserRequest::Kind::kReply,
      .message = "Reply in other surface",
  };
  const TaskUiId passive_id = model_.AddTask(std::move(passive_task));
  ASSERT_TRUE(model_.GetTask(passive_id)->user_request->id.is_null());
  // Active answerable prompt with a non-zero request ID.
  const TaskUiId active_id = model_.AddTask(MakeTask("Active"));
  model_.SetUserRequest(
      active_id,
      ActorTaskUiModel::UserRequest{
          .kind = ActorTaskUiModel::UserRequest::Kind::kConfirmation,
          .message = "Confirm?",
      },
      Controls({Control::kStop}));
  client_.FlushForTesting();

  const ActorTaskUiModel::UserRequestId active_request_id =
      model_.GetTask(active_id)->user_request->id;
  ASSERT_FALSE(active_request_id.is_null());

  handler_remote_->AnswerUserRequest(unknown_id.value(), make_confirm(1u));
  handler_remote_->AnswerUserRequest(running_id.value(), make_confirm(1u));
  handler_remote_->AnswerUserRequest(
      passive_id.value(),
      mojom::UserResponse::New(0u, mojom::UserResponseData::NewReply(
                                       mojom::ReplyResponse::New(nullptr))));
  handler_remote_->AnswerUserRequest(
      active_id.value(), make_confirm(active_request_id.value() + 1u));
  handler_remote_.FlushForTesting();

  EXPECT_TRUE(model_.answered_user_requests(unknown_id).empty());
  EXPECT_TRUE(model_.answered_user_requests(running_id).empty());
  EXPECT_TRUE(model_.answered_user_requests(passive_id).empty());
  EXPECT_TRUE(model_.answered_user_requests(active_id).empty());
}

TEST_F(ActorTaskListHandlerTest, AllowedControlResultReachesClient) {
  BindHandler();
  const TaskUiId id =
      model_.AddTask(MakeTask("Book a flight", Controls({Control::kStop})));
  client_.FlushForTesting();
  ASSERT_EQ(client_.updates().size(), 1u);

  handler_remote_->Stop(id.value());
  // The model applies the control in a posted task, then notifies the client.
  ASSERT_TRUE(
      base::test::RunUntil([&] { return client_.updates().size() == 2u; }));

  EXPECT_EQ(client_.updates()[1]->id, id.value());
  EXPECT_EQ(client_.updates()[1]->lifecycle, mojom::Lifecycle::kCancelled);
}

TEST_F(ActorTaskListHandlerTest, PassesUnknownIdToModel) {
  BindHandler();
  const TaskUiId id = model_.AddTask(MakeTask("Book a flight"));
  const TaskUiId unknown_id = TaskUiId::FromUnsafeValue(id.value() + 1);

  handler_remote_->Stop(unknown_id.value());
  handler_remote_->FocusTab(unknown_id.value());
  handler_remote_.FlushForTesting();

  // The model, not the handler, ignores IDs it doesn't list.
  EXPECT_EQ(model_.stop_call_count(unknown_id), 1);
  EXPECT_EQ(model_.focus_tab_call_count(unknown_id), 1);
}

}  // namespace
}  // namespace actor_task
