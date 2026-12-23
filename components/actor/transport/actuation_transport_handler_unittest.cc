// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/actor/transport/actuation_transport_handler.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/strings/strcat.h"
#include "base/types/expected.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/actuation_delegate.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/payload_type_mapping.h"
#include "components/stream_transport/public/transport_session.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

proto::PauseTaskResponse MakePauseTaskResponse(
    proto::PauseTaskResponse::Status status) {
  proto::PauseTaskResponse response;
  response.set_status(status);
  return response;
}

proto::TaskStopped MakeTaskStopped(proto::TaskStopped::Reason reason) {
  proto::TaskStopped task_stopped;
  task_stopped.set_reason(reason);
  return task_stopped;
}

class FakeTransportSession : public stream_transport::TransportSession {
 public:
  explicit FakeTransportSession(std::string_view session_id)
      : session_id_(session_id) {}
  ~FakeTransportSession() override = default;

  std::string_view GetSessionId() const override { return session_id_; }

  base::expected<void, stream_transport::SendUpstreamMessageError>
  SendUpstreamMessage(stream_transport::PayloadType payload_type,
                      const google::protobuf::MessageLite& message) override {
    sent_payload_types_.push_back(payload_type);
    proto::BrowserToServerPayload upstream;
    EXPECT_TRUE(upstream.ParseFromString(message.SerializeAsString()));
    sent_messages_.push_back(std::move(upstream));
    return {};
  }

  void OnWakeMessage(stream_transport::PayloadType payload_type,
                     std::string_view serialized_payload) override {}

  void Close() override {}

  const std::vector<stream_transport::PayloadType>& sent_payload_types() const {
    return sent_payload_types_;
  }

  const std::vector<proto::BrowserToServerPayload>& sent_messages() const {
    return sent_messages_;
  }

 private:
  std::string session_id_;
  std::vector<stream_transport::PayloadType> sent_payload_types_;
  std::vector<proto::BrowserToServerPayload> sent_messages_;
};

class FakeActuationDelegate : public ActuationDelegate {
 public:
  FakeActuationDelegate() = default;
  ~FakeActuationDelegate() override = default;

  void StartTask(const proto::StartTaskRequest& request,
                 StartTaskCallback callback) override {
    ++start_task_call_count_;
    last_start_request_ = request;
    pending_start_callback_ = std::move(callback);
  }

  void StopTask(TaskId task_id,
                const proto::StopTaskRequest& request,
                StopTaskCallback callback) override {
    last_stop_task_id_ = task_id;
    last_stop_request_ = request;
    stopped_task_ids_.push_back(task_id);
    std::move(callback).Run(true);
  }

  void PauseTask(TaskId task_id,
                 const proto::PauseTaskRequest& request,
                 PauseTaskCallback callback) override {
    last_pause_task_id_ = task_id;
    last_pause_request_ = request;
    pending_pause_callback_ = std::move(callback);
  }

  void ResumeTask(TaskId task_id,
                  const proto::ResumeTaskRequest& request,
                  ResumeTaskCallback callback) override {
    last_resume_task_id_ = task_id;
    last_resume_request_ = request;
    pending_resume_callback_ = std::move(callback);
  }

  void Act(TaskId task_id,
           const proto::PerformActionsRequest& request,
           ActCallback callback) override {
    last_act_task_id_ = task_id;
    last_perform_actions_request_ = request;
    pending_act_callback_ = std::move(callback);
  }

  void ResolveYield(TaskId task_id,
                    const proto::ResolveYieldRequest& request,
                    ResolveYieldCallback callback) override {
    last_resolve_yield_task_id_ = task_id;
    last_resolve_yield_request_ = request;
    pending_resolve_yield_callback_ = std::move(callback);
  }

  int start_task_call_count() const { return start_task_call_count_; }
  const std::optional<proto::StartTaskRequest>& last_start_request() const {
    return last_start_request_;
  }
  StartTaskCallback TakeStartCallback() {
    return std::move(pending_start_callback_);
  }

  const std::optional<TaskId>& last_stop_task_id() const {
    return last_stop_task_id_;
  }
  const std::optional<proto::StopTaskRequest>& last_stop_request() const {
    return last_stop_request_;
  }
  const std::vector<TaskId>& stopped_task_ids() const {
    return stopped_task_ids_;
  }

  const std::optional<TaskId>& last_pause_task_id() const {
    return last_pause_task_id_;
  }
  const std::optional<proto::PauseTaskRequest>& last_pause_request() const {
    return last_pause_request_;
  }
  PauseTaskCallback TakePauseCallback() {
    return std::move(pending_pause_callback_);
  }

  const std::optional<TaskId>& last_resume_task_id() const {
    return last_resume_task_id_;
  }
  const std::optional<proto::ResumeTaskRequest>& last_resume_request() const {
    return last_resume_request_;
  }
  ResumeTaskCallback TakeResumeCallback() {
    return std::move(pending_resume_callback_);
  }

  const std::optional<TaskId>& last_act_task_id() const {
    return last_act_task_id_;
  }
  const std::optional<proto::PerformActionsRequest>&
  last_perform_actions_request() const {
    return last_perform_actions_request_;
  }
  ActCallback TakeActCallback() { return std::move(pending_act_callback_); }

  const std::optional<TaskId>& last_resolve_yield_task_id() const {
    return last_resolve_yield_task_id_;
  }
  const std::optional<proto::ResolveYieldRequest>& last_resolve_yield_request()
      const {
    return last_resolve_yield_request_;
  }
  ResolveYieldCallback TakeResolveYieldCallback() {
    return std::move(pending_resolve_yield_callback_);
  }

 private:
  int start_task_call_count_ = 0;
  std::optional<proto::StartTaskRequest> last_start_request_;
  StartTaskCallback pending_start_callback_;

  std::optional<TaskId> last_stop_task_id_;
  std::optional<proto::StopTaskRequest> last_stop_request_;
  std::vector<TaskId> stopped_task_ids_;

  std::optional<TaskId> last_pause_task_id_;
  std::optional<proto::PauseTaskRequest> last_pause_request_;
  PauseTaskCallback pending_pause_callback_;

  std::optional<TaskId> last_resume_task_id_;
  std::optional<proto::ResumeTaskRequest> last_resume_request_;
  ResumeTaskCallback pending_resume_callback_;

  std::optional<TaskId> last_act_task_id_;
  std::optional<proto::PerformActionsRequest> last_perform_actions_request_;
  ActCallback pending_act_callback_;

  std::optional<TaskId> last_resolve_yield_task_id_;
  std::optional<proto::ResolveYieldRequest> last_resolve_yield_request_;
  ResolveYieldCallback pending_resolve_yield_callback_;
};

class ActuationTransportHandlerTest : public testing::Test {
 protected:
  void SetUp() override {
    auto delegate = std::make_unique<FakeActuationDelegate>();
    delegate_ = delegate.get();
    handler_ = std::make_unique<ActuationTransportHandler>(&session_,
                                                           std::move(delegate));
  }

  void TearDown() override {
    delegate_ = nullptr;
    handler_.reset();
  }

  void StartSessionTask(int32_t task_id, std::string_view external_task_id) {
    proto::ServerToBrowserPayload start_msg;
    start_msg.set_task_id(std::string(external_task_id));
    start_msg.mutable_start_task();
    handler_->OnMessage(stream_transport::PayloadType::kActuation,
                        start_msg.SerializeAsString());
    proto::StartTaskResponse response;
    response.set_status(proto::StartTaskResponse::STATUS_OK);
    delegate_->TakeStartCallback().Run(TaskId(task_id), std::move(response));
  }

  FakeTransportSession session_{"session_123"};
  raw_ptr<FakeActuationDelegate> delegate_ = nullptr;
  std::unique_ptr<ActuationTransportHandler> handler_;
};

TEST_F(ActuationTransportHandlerTest,
       StartTaskForwardsAndSendsUpstreamResponse) {
  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-1");
  downstream.set_request_id("req_start_1");
  downstream.mutable_start_task()->set_task_title("Book flight");
  downstream.mutable_start_task()->add_target_surfaces()->set_tab_id(42);

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  ASSERT_TRUE(delegate_->last_start_request().has_value());
  EXPECT_EQ(delegate_->last_start_request()->task_title(), "Book flight");
  ASSERT_EQ(delegate_->last_start_request()->target_surfaces_size(), 1);
  EXPECT_EQ(delegate_->last_start_request()->target_surfaces(0).tab_id(), 42);

  proto::StartTaskResponse response;
  response.set_status(proto::StartTaskResponse::STATUS_OK);
  response.add_bound_surfaces()->set_tab_id(42);
  delegate_->TakeStartCallback().Run(TaskId(7), std::move(response));

  ASSERT_EQ(session_.sent_messages().size(), 1u);
  EXPECT_EQ(session_.sent_payload_types()[0],
            stream_transport::PayloadType::kActuation);
  const auto& upstream = session_.sent_messages()[0];
  EXPECT_EQ(upstream.task_id(), "server-task-1");
  EXPECT_EQ(upstream.request_id(), "req_start_1");
  ASSERT_TRUE(upstream.has_start_task());
  EXPECT_EQ(upstream.start_task().status(),
            proto::StartTaskResponse::STATUS_OK);
  ASSERT_EQ(upstream.start_task().bound_surfaces_size(), 1);
  EXPECT_EQ(upstream.start_task().bound_surfaces(0).tab_id(), 42);
}

TEST_F(ActuationTransportHandlerTest, StartTaskWithoutTaskIdIsRejected) {
  proto::ServerToBrowserPayload start_msg;
  start_msg.set_request_id("req_start_no_id");
  start_msg.mutable_start_task()->set_task_title("Book flight");

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());

  EXPECT_EQ(delegate_->start_task_call_count(), 0);
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  const auto& reply = session_.sent_messages()[0];
  EXPECT_TRUE(reply.task_id().empty());
  EXPECT_EQ(reply.request_id(), "req_start_no_id");
  ASSERT_TRUE(reply.has_start_task());
  EXPECT_EQ(reply.start_task().status(),
            proto::StartTaskResponse::STATUS_MISSING_TASK_ID);
}

TEST_F(ActuationTransportHandlerTest,
       StartTaskWithServerTaskIdRoutesPerformActionsAndStopTask) {
  proto::ServerToBrowserPayload start_msg;
  start_msg.set_task_id("server-task-1");
  start_msg.set_request_id("req_start_1");
  start_msg.mutable_start_task()->set_task_title("Book flight");

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());

  ASSERT_TRUE(delegate_->last_start_request().has_value());
  EXPECT_EQ(delegate_->last_start_request()->task_title(), "Book flight");

  proto::StartTaskResponse start_response;
  start_response.set_status(proto::StartTaskResponse::STATUS_OK);
  delegate_->TakeStartCallback().Run(TaskId(7), std::move(start_response));

  ASSERT_EQ(session_.sent_messages().size(), 1u);
  EXPECT_EQ(session_.sent_messages()[0].task_id(), "server-task-1");
  EXPECT_EQ(session_.sent_messages()[0].request_id(), "req_start_1");
  EXPECT_EQ(session_.sent_messages()[0].start_task().status(),
            proto::StartTaskResponse::STATUS_OK);

  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-1");
  act_msg.set_request_id("req_act_1");
  act_msg.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());

  ASSERT_TRUE(delegate_->last_act_task_id().has_value());
  EXPECT_EQ(*delegate_->last_act_task_id(), TaskId(7));

  proto::PerformActionsResponse act_response;
  act_response.set_status(proto::PerformActionsResponse::STATUS_OK);
  delegate_->TakeActCallback().Run(std::move(act_response));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_id(), "server-task-1");
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_act_1");
  EXPECT_EQ(session_.sent_messages()[1].perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-1");
  stop_msg.set_request_id("req_stop_1");
  stop_msg.mutable_stop_task()->set_reason(
      proto::StopTaskRequest::TASK_COMPLETED);
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());

  ASSERT_TRUE(delegate_->last_stop_task_id().has_value());
  EXPECT_EQ(*delegate_->last_stop_task_id(), TaskId(7));
  ASSERT_EQ(session_.sent_messages().size(), 3u);
  EXPECT_EQ(session_.sent_messages()[2].task_id(), "server-task-1");
  EXPECT_EQ(session_.sent_messages()[2].request_id(), "req_stop_1");
  EXPECT_EQ(session_.sent_messages()[2].stop_task().status(),
            proto::StopTaskResponse::STATUS_OK);
}

TEST_F(ActuationTransportHandlerTest,
       DuplicateStartTaskIdCreatesNoSecondChromeTask) {
  StartSessionTask(7, "server-task-1");
  EXPECT_EQ(delegate_->start_task_call_count(), 1);
  ASSERT_EQ(session_.sent_messages().size(), 1u);

  proto::ServerToBrowserPayload duplicate_start;
  duplicate_start.set_task_id("server-task-1");
  duplicate_start.set_request_id("req_start_dup");
  duplicate_start.mutable_start_task()->set_task_title("Duplicate task");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      duplicate_start.SerializeAsString());

  EXPECT_EQ(delegate_->start_task_call_count(), 1);
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  const auto& dup_reply = session_.sent_messages()[1];
  EXPECT_EQ(dup_reply.task_id(), "server-task-1");
  EXPECT_EQ(dup_reply.request_id(), "req_start_dup");
  ASSERT_TRUE(dup_reply.has_start_task());
  EXPECT_EQ(dup_reply.start_task().status(),
            proto::StartTaskResponse::STATUS_DUPLICATE_TASK_ID);

  // Original task mapping remains intact.
  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-1");
  act_msg.set_request_id("req_act_after_dup");
  act_msg.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());
  ASSERT_TRUE(delegate_->last_act_task_id().has_value());
  EXPECT_EQ(*delegate_->last_act_task_id(), TaskId(7));
}

TEST_F(ActuationTransportHandlerTest,
       DuplicateStartTaskIdWhileStartIsPendingIsRejected) {
  proto::ServerToBrowserPayload first_start;
  first_start.set_task_id("server-task-1");
  first_start.set_request_id("req_start_1");
  first_start.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      first_start.SerializeAsString());
  EXPECT_EQ(delegate_->start_task_call_count(), 1);
  // The delegate has not replied yet, so nothing has been sent upstream.
  EXPECT_TRUE(session_.sent_messages().empty());

  proto::ServerToBrowserPayload duplicate_start;
  duplicate_start.set_task_id("server-task-1");
  duplicate_start.set_request_id("req_start_dup");
  duplicate_start.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      duplicate_start.SerializeAsString());

  EXPECT_EQ(delegate_->start_task_call_count(), 1);
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  EXPECT_EQ(session_.sent_messages()[0].request_id(), "req_start_dup");
  EXPECT_EQ(session_.sent_messages()[0].start_task().status(),
            proto::StartTaskResponse::STATUS_DUPLICATE_TASK_ID);

  // Completing the original start still records the mapping.
  proto::StartTaskResponse response;
  response.set_status(proto::StartTaskResponse::STATUS_OK);
  delegate_->TakeStartCallback().Run(TaskId(7), std::move(response));
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_start_1");
  EXPECT_EQ(session_.sent_messages()[1].start_task().status(),
            proto::StartTaskResponse::STATUS_OK);

  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-1");
  act_msg.set_request_id("req_act_1");
  act_msg.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());
  ASSERT_TRUE(delegate_->last_act_task_id().has_value());
  EXPECT_EQ(*delegate_->last_act_task_id(), TaskId(7));
}

TEST_F(ActuationTransportHandlerTest, TaskIdCanBeReusedAfterFailedStartTask) {
  proto::ServerToBrowserPayload start_msg;
  start_msg.set_task_id("server-task-1");
  start_msg.set_request_id("req_start_1");
  start_msg.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());
  proto::StartTaskResponse failed_response;
  failed_response.set_status(
      proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
  delegate_->TakeStartCallback().Run(TaskId(), std::move(failed_response));
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  EXPECT_EQ(session_.sent_messages()[0].start_task().status(),
            proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);

  // The failed start released the ID, so a retry reaches the delegate.
  StartSessionTask(7, "server-task-1");
  EXPECT_EQ(delegate_->start_task_call_count(), 2);
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].start_task().status(),
            proto::StartTaskResponse::STATUS_OK);
}

TEST_F(ActuationTransportHandlerTest,
       TwoServerTasksInOneSessionRouteToTheirOwnTaskIds) {
  StartSessionTask(10, "server-task-a");
  StartSessionTask(20, "server-task-b");

  proto::ServerToBrowserPayload act_b;
  act_b.set_task_id("server-task-b");
  act_b.set_request_id("req_act_b");
  act_b.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_b.SerializeAsString());
  ASSERT_TRUE(delegate_->last_act_task_id().has_value());
  EXPECT_EQ(*delegate_->last_act_task_id(), TaskId(20));
  proto::PerformActionsResponse response_b;
  response_b.set_status(proto::PerformActionsResponse::STATUS_OK);
  delegate_->TakeActCallback().Run(std::move(response_b));
  EXPECT_EQ(session_.sent_messages().back().task_id(), "server-task-b");

  proto::ServerToBrowserPayload act_a;
  act_a.set_task_id("server-task-a");
  act_a.set_request_id("req_act_a");
  act_a.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_a.SerializeAsString());
  ASSERT_TRUE(delegate_->last_act_task_id().has_value());
  EXPECT_EQ(*delegate_->last_act_task_id(), TaskId(10));
  proto::PerformActionsResponse response_a;
  response_a.set_status(proto::PerformActionsResponse::STATUS_OK);
  delegate_->TakeActCallback().Run(std::move(response_a));
  EXPECT_EQ(session_.sent_messages().back().task_id(), "server-task-a");

  proto::ServerToBrowserPayload stop_a;
  stop_a.set_task_id("server-task-a");
  stop_a.set_request_id("req_stop_a");
  stop_a.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_a.SerializeAsString());
  ASSERT_TRUE(delegate_->last_stop_task_id().has_value());
  EXPECT_EQ(*delegate_->last_stop_task_id(), TaskId(10));
}

TEST_F(ActuationTransportHandlerTest,
       StopTaskRemovesMappingSoSubsequentPerformActionsFails) {
  StartSessionTask(7, "server-task-1");

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-1");
  stop_msg.set_request_id("req_stop_1");
  stop_msg.mutable_stop_task()->set_reason(
      proto::StopTaskRequest::TASK_COMPLETED);
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].stop_task().status(),
            proto::StopTaskResponse::STATUS_OK);

  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-1");
  act_msg.set_request_id("req_act_after_stop");
  act_msg.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());

  EXPECT_FALSE(delegate_->last_act_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 3u);
  const auto& act_reply = session_.sent_messages()[2];
  EXPECT_EQ(act_reply.task_id(), "server-task-1");
  EXPECT_EQ(act_reply.request_id(), "req_act_after_stop");
  ASSERT_TRUE(act_reply.has_task_stopped());
  EXPECT_EQ(act_reply.task_stopped().reason(),
            proto::TaskStopped::TASK_NOT_FOUND);
}

TEST_F(ActuationTransportHandlerTest,
       StopTaskForwardsOwnedTaskOnceAndSendsResponse) {
  StartSessionTask(7, "server-task-7");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.set_request_id("req_stop_1");
  downstream.mutable_stop_task()->set_reason(
      proto::StopTaskRequest::USER_CANCELLED);

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  ASSERT_TRUE(delegate_->last_stop_task_id().has_value());
  EXPECT_EQ(*delegate_->last_stop_task_id(), TaskId(7));
  ASSERT_TRUE(delegate_->last_stop_request().has_value());
  EXPECT_EQ(delegate_->last_stop_request()->reason(),
            proto::StopTaskRequest::USER_CANCELLED);
  EXPECT_EQ(delegate_->stopped_task_ids().size(), 1u);
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_id(), "server-task-7");
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_stop_1");
  ASSERT_TRUE(session_.sent_messages()[1].has_stop_task());
  EXPECT_EQ(session_.sent_messages()[1].stop_task().status(),
            proto::StopTaskResponse::STATUS_OK);

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());
  EXPECT_EQ(delegate_->stopped_task_ids().size(), 1u);
  ASSERT_EQ(session_.sent_messages().size(), 3u);
  EXPECT_EQ(session_.sent_messages()[2].task_id(), "server-task-7");
  EXPECT_EQ(session_.sent_messages()[2].request_id(), "req_stop_1");
  ASSERT_TRUE(session_.sent_messages()[2].has_stop_task());
  EXPECT_EQ(session_.sent_messages()[2].stop_task().status(),
            proto::StopTaskResponse::STATUS_FAILED);
}

TEST_F(ActuationTransportHandlerTest, StopTaskRejectsUnownedTask) {
  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-unowned");
  downstream.set_request_id("req_stop_unowned");
  downstream.mutable_stop_task()->set_reason(
      proto::StopTaskRequest::TASK_COMPLETED);

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());
  EXPECT_FALSE(delegate_->last_stop_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  EXPECT_EQ(session_.sent_messages()[0].task_id(), "server-task-unowned");
  EXPECT_EQ(session_.sent_messages()[0].request_id(), "req_stop_unowned");
  ASSERT_TRUE(session_.sent_messages()[0].has_stop_task());
  EXPECT_EQ(session_.sent_messages()[0].stop_task().status(),
            proto::StopTaskResponse::STATUS_FAILED);

  downstream.set_task_id("unknown-task");
  downstream.set_request_id("req_stop_unknown");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());
  EXPECT_FALSE(delegate_->last_stop_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_id(), "unknown-task");
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_stop_unknown");
  ASSERT_TRUE(session_.sent_messages()[1].has_stop_task());
  EXPECT_EQ(session_.sent_messages()[1].stop_task().status(),
            proto::StopTaskResponse::STATUS_FAILED);
}

TEST_F(ActuationTransportHandlerTest,
       StopTaskWhileStartIsPendingStopsTaskOnceStarted) {
  proto::ServerToBrowserPayload start_msg;
  start_msg.set_task_id("server-task-1");
  start_msg.set_request_id("req_start_1");
  start_msg.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-1");
  stop_msg.set_request_id("req_stop_1");
  stop_msg.mutable_stop_task()->set_reason(
      proto::StopTaskRequest::USER_CANCELLED);
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  // The stop is queued until the start completes.
  EXPECT_FALSE(delegate_->last_stop_task_id().has_value());
  EXPECT_TRUE(session_.sent_messages().empty());

  proto::StartTaskResponse response;
  response.set_status(proto::StartTaskResponse::STATUS_OK);
  delegate_->TakeStartCallback().Run(TaskId(7), std::move(response));

  ASSERT_TRUE(delegate_->last_stop_task_id().has_value());
  EXPECT_EQ(*delegate_->last_stop_task_id(), TaskId(7));
  ASSERT_TRUE(delegate_->last_stop_request().has_value());
  EXPECT_EQ(delegate_->last_stop_request()->reason(),
            proto::StopTaskRequest::USER_CANCELLED);
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[0].request_id(), "req_start_1");
  EXPECT_EQ(session_.sent_messages()[0].start_task().status(),
            proto::StartTaskResponse::STATUS_OK);
  EXPECT_EQ(session_.sent_messages()[1].task_id(), "server-task-1");
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_stop_1");
  ASSERT_TRUE(session_.sent_messages()[1].has_stop_task());
  EXPECT_EQ(session_.sent_messages()[1].stop_task().status(),
            proto::StopTaskResponse::STATUS_OK);

  // The stopped task is not tracked, so later actions fail.
  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-1");
  act_msg.set_request_id("req_act_after_stop");
  act_msg.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());
  EXPECT_FALSE(delegate_->last_act_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 3u);
  EXPECT_EQ(session_.sent_messages()[2].task_stopped().reason(),
            proto::TaskStopped::TASK_NOT_FOUND);
}

TEST_F(ActuationTransportHandlerTest,
       StopTaskWhileStartIsPendingFailsIfStartFails) {
  proto::ServerToBrowserPayload start_msg;
  start_msg.set_task_id("server-task-1");
  start_msg.set_request_id("req_start_1");
  start_msg.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-1");
  stop_msg.set_request_id("req_stop_1");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  EXPECT_TRUE(session_.sent_messages().empty());

  proto::StartTaskResponse failed_response;
  failed_response.set_status(
      proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
  delegate_->TakeStartCallback().Run(TaskId(), std::move(failed_response));

  EXPECT_FALSE(delegate_->last_stop_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[0].request_id(), "req_start_1");
  EXPECT_EQ(session_.sent_messages()[0].start_task().status(),
            proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
  EXPECT_EQ(session_.sent_messages()[1].task_id(), "server-task-1");
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_stop_1");
  ASSERT_TRUE(session_.sent_messages()[1].has_stop_task());
  EXPECT_EQ(session_.sent_messages()[1].stop_task().status(),
            proto::StopTaskResponse::STATUS_FAILED);
}

TEST_F(ActuationTransportHandlerTest,
       SecondStopTaskWhileStartIsPendingIsRejected) {
  proto::ServerToBrowserPayload start_msg;
  start_msg.set_task_id("server-task-1");
  start_msg.set_request_id("req_start_1");
  start_msg.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-1");
  stop_msg.set_request_id("req_stop_1");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  EXPECT_TRUE(session_.sent_messages().empty());

  stop_msg.set_request_id("req_stop_2");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  EXPECT_EQ(session_.sent_messages()[0].request_id(), "req_stop_2");
  EXPECT_EQ(session_.sent_messages()[0].stop_task().status(),
            proto::StopTaskResponse::STATUS_FAILED);

  // The first stop still runs once the start completes.
  proto::StartTaskResponse response;
  response.set_status(proto::StartTaskResponse::STATUS_OK);
  delegate_->TakeStartCallback().Run(TaskId(7), std::move(response));
  EXPECT_EQ(delegate_->stopped_task_ids(), std::vector<TaskId>{TaskId(7)});
  ASSERT_EQ(session_.sent_messages().size(), 3u);
  EXPECT_EQ(session_.sent_messages()[2].request_id(), "req_stop_1");
  EXPECT_EQ(session_.sent_messages()[2].stop_task().status(),
            proto::StopTaskResponse::STATUS_OK);
}

TEST_F(ActuationTransportHandlerTest, ActWhileStartIsPendingIsRejected) {
  proto::ServerToBrowserPayload start_msg;
  start_msg.set_task_id("server-task-1");
  start_msg.set_request_id("req_start_1");
  start_msg.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());

  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-1");
  act_msg.set_request_id("req_act_1");
  act_msg.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());

  EXPECT_FALSE(delegate_->last_act_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  const auto& act_reply = session_.sent_messages()[0];
  EXPECT_EQ(act_reply.task_id(), "server-task-1");
  EXPECT_EQ(act_reply.request_id(), "req_act_1");
  ASSERT_TRUE(act_reply.has_perform_actions());
  EXPECT_EQ(act_reply.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  EXPECT_EQ(
      act_reply.perform_actions().action_status_code(),
      static_cast<int32_t>(mojom::ActionResultCode::kInvalidTaskStateForAct));

  // Once the start completes, actions reach the delegate.
  proto::StartTaskResponse response;
  response.set_status(proto::StartTaskResponse::STATUS_OK);
  delegate_->TakeStartCallback().Run(TaskId(7), std::move(response));
  act_msg.set_request_id("req_act_2");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());
  ASSERT_TRUE(delegate_->last_act_task_id().has_value());
  EXPECT_EQ(*delegate_->last_act_task_id(), TaskId(7));
}

TEST_F(ActuationTransportHandlerTest, ActForwardsOwnedTaskAndSendsResponse) {
  StartSessionTask(7, "server-task-7");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.set_request_id("req_act_1");
  downstream.mutable_perform_actions()->add_actions()->mutable_wait();

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  ASSERT_TRUE(delegate_->last_act_task_id().has_value());
  EXPECT_EQ(*delegate_->last_act_task_id(), TaskId(7));
  ASSERT_TRUE(delegate_->last_perform_actions_request().has_value());
  EXPECT_EQ(delegate_->last_perform_actions_request()->actions_size(), 1);

  proto::PerformActionsResponse act_response;
  act_response.set_status(proto::PerformActionsResponse::STATUS_OK);
  act_response.set_action_status_code(0);
  delegate_->TakeActCallback().Run(std::move(act_response));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  const auto& upstream = session_.sent_messages()[1];
  EXPECT_EQ(upstream.task_id(), "server-task-7");
  EXPECT_EQ(upstream.request_id(), "req_act_1");
  ASSERT_TRUE(upstream.has_perform_actions());
  EXPECT_EQ(upstream.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(upstream.perform_actions().action_status_code(), 0);
}

TEST_F(ActuationTransportHandlerTest,
       ActErasesActiveTaskWhenTaskStoppedDuringAct) {
  StartSessionTask(7, "7");
  StartSessionTask(8, "8");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("7");
  downstream.set_request_id("req_act_task_went_away");
  downstream.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  proto::PerformActionsResponse task_went_away_response;
  task_went_away_response.set_status(
      proto::PerformActionsResponse::STATUS_TAB_DISCONNECTED);
  task_went_away_response.set_action_status_code(
      static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));
  delegate_->TakeActCallback().Run(std::move(task_went_away_response));

  // Subsequent `StopTask` for task 7 should see it already removed from
  // `active_tasks_` and not invoke `delegate_->StopTask(TaskId(7))`.
  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("7");
  stop_msg.set_request_id("req_stop_after_task_went_away");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  EXPECT_TRUE(delegate_->stopped_task_ids().empty());

  downstream.set_task_id("8");
  downstream.set_request_id("req_act_user_navigated_away");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  proto::PerformActionsResponse user_navigated_away_response;
  user_navigated_away_response.set_status(
      proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  user_navigated_away_response.set_action_status_code(
      static_cast<int32_t>(mojom::ActionResultCode::kUserNavigatedAway));
  delegate_->TakeActCallback().Run(std::move(user_navigated_away_response));

  stop_msg.set_task_id("8");
  stop_msg.set_request_id("req_stop_after_user_navigated_away");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  EXPECT_TRUE(delegate_->stopped_task_ids().empty());
}

TEST_F(ActuationTransportHandlerTest,
       ActRetainsActiveTaskOnNonTerminalActionFailure) {
  StartSessionTask(7, "7");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("7");
  downstream.set_request_id("req_act_recoverable_fail");
  downstream.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  proto::PerformActionsResponse action_failed_response;
  action_failed_response.set_status(
      proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  action_failed_response.set_action_status_code(
      static_cast<int32_t>(mojom::ActionResultCode::kElementDisabled));
  delegate_->TakeActCallback().Run(std::move(action_failed_response));

  // A recoverable failure (or `kTabWentAway` on a single action) keeps task 7
  // in `active_tasks_`, allowing subsequent `PerformActions` and `StopTask`
  // requests to reach `delegate_`.
  downstream.set_request_id("req_act_tab_went_away");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());
  ASSERT_TRUE(delegate_->last_act_task_id().has_value());
  EXPECT_EQ(*delegate_->last_act_task_id(), TaskId(7));

  proto::PerformActionsResponse tab_went_away_response;
  tab_went_away_response.set_status(
      proto::PerformActionsResponse::STATUS_TAB_DISCONNECTED);
  tab_went_away_response.set_action_status_code(
      static_cast<int32_t>(mojom::ActionResultCode::kTabWentAway));
  delegate_->TakeActCallback().Run(std::move(tab_went_away_response));

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("7");
  stop_msg.set_request_id("req_stop_after_recoverable_fail");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  EXPECT_EQ(delegate_->stopped_task_ids(), std::vector<TaskId>{TaskId(7)});
}

TEST_F(ActuationTransportHandlerTest, ActRejectsUnownedTask) {
  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-unowned");
  downstream.set_request_id("req_act_unowned");
  downstream.mutable_perform_actions();

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  EXPECT_FALSE(delegate_->last_act_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  const auto& upstream = session_.sent_messages()[0];
  EXPECT_EQ(upstream.task_id(), "server-task-unowned");
  EXPECT_EQ(upstream.request_id(), "req_act_unowned");
  ASSERT_TRUE(upstream.has_task_stopped());
  EXPECT_EQ(upstream.task_stopped().reason(),
            proto::TaskStopped::TASK_NOT_FOUND);
}

TEST_F(ActuationTransportHandlerTest, ActSendsTaskStoppedFromDelegate) {
  StartSessionTask(7, "server-task-7");
  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.set_request_id("req_act");
  downstream.mutable_perform_actions();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  delegate_->TakeActCallback().Run(
      base::unexpected(MakeTaskStopped(proto::TaskStopped::STOPPED_BY_USER)));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_stopped().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActuationTransportHandlerTest, ActTaskStoppedKeepsRequestId) {
  StartSessionTask(7, "server-task-7");
  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.set_request_id("req_act");
  downstream.mutable_perform_actions();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  delegate_->TakeActCallback().Run(
      base::unexpected(MakeTaskStopped(proto::TaskStopped::STOPPED_BY_USER)));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_act");
}

TEST_F(ActuationTransportHandlerTest, TaskStoppedForgetsTheTask) {
  StartSessionTask(7, "server-task-7");
  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-7");
  act_msg.mutable_perform_actions();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());
  delegate_->TakeActCallback().Run(
      base::unexpected(MakeTaskStopped(proto::TaskStopped::TAB_DETACHED)));

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-7");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());

  EXPECT_TRUE(delegate_->stopped_task_ids().empty());
}

TEST_F(ActuationTransportHandlerTest,
       StaleTaskStoppedDoesNotForgetRestartedTask) {
  StartSessionTask(7, "server-task-7");
  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-7");
  act_msg.mutable_perform_actions();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());
  ActuationDelegate::ActCallback stale_act_callback =
      delegate_->TakeActCallback();
  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-7");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  StartSessionTask(8, "server-task-7");

  std::move(stale_act_callback)
      .Run(base::unexpected(
          MakeTaskStopped(proto::TaskStopped::STOPPED_BY_USER)));
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());

  EXPECT_EQ(delegate_->last_act_task_id(), TaskId(8));
}

TEST_F(ActuationTransportHandlerTest,
       StaleStoppedActResponseDoesNotForgetRestartedTask) {
  StartSessionTask(7, "server-task-7");
  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-7");
  act_msg.mutable_perform_actions();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());
  ActuationDelegate::ActCallback stale_act_callback =
      delegate_->TakeActCallback();
  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-7");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  StartSessionTask(8, "server-task-7");
  proto::PerformActionsResponse stopped_response;
  stopped_response.set_status(
      proto::PerformActionsResponse::STATUS_TASK_CANCELLED);
  stopped_response.set_action_status_code(
      static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));

  std::move(stale_act_callback).Run(std::move(stopped_response));
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());

  EXPECT_EQ(delegate_->last_act_task_id(), TaskId(8));
}

TEST_F(ActuationTransportHandlerTest, PauseTaskSendsTaskStoppedFromDelegate) {
  StartSessionTask(7, "server-task-7");
  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.mutable_pause_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  delegate_->TakePauseCallback().Run(base::unexpected(
      MakeTaskStopped(proto::TaskStopped::USER_NAVIGATED_AWAY)));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_stopped().reason(),
            proto::TaskStopped::USER_NAVIGATED_AWAY);
}

TEST_F(ActuationTransportHandlerTest, ResumeTaskSendsTaskStoppedFromDelegate) {
  StartSessionTask(7, "server-task-7");
  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.mutable_resume_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  delegate_->TakeResumeCallback().Run(
      base::unexpected(MakeTaskStopped(proto::TaskStopped::STOPPED_BY_USER)));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_stopped().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActuationTransportHandlerTest,
       ResolveYieldSendsTaskStoppedFromDelegate) {
  StartSessionTask(7, "server-task-7");
  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.mutable_resolve_yield()->set_yield_id("yield-7");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  delegate_->TakeResolveYieldCallback().Run(
      base::unexpected(MakeTaskStopped(proto::TaskStopped::BROWSER_SHUTDOWN)));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_stopped().reason(),
            proto::TaskStopped::BROWSER_SHUTDOWN);
}

TEST_F(ActuationTransportHandlerTest,
       PauseTaskForwardsOwnedTaskAndSendsResponse) {
  StartSessionTask(7, "server-task-7");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.set_request_id("req_pause_1");
  downstream.mutable_pause_task()->set_reason(
      proto::PauseTaskRequest::YIELD_TO_USER);

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  ASSERT_TRUE(delegate_->last_pause_task_id().has_value());
  EXPECT_EQ(*delegate_->last_pause_task_id(), TaskId(7));
  ASSERT_TRUE(delegate_->last_pause_request().has_value());
  EXPECT_EQ(delegate_->last_pause_request()->reason(),
            proto::PauseTaskRequest::YIELD_TO_USER);

  delegate_->TakePauseCallback().Run(
      MakePauseTaskResponse(proto::PauseTaskResponse::STATUS_OK));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  const auto& upstream = session_.sent_messages()[1];
  EXPECT_EQ(upstream.task_id(), "server-task-7");
  EXPECT_EQ(upstream.request_id(), "req_pause_1");
  ASSERT_TRUE(upstream.has_pause_task());
  EXPECT_EQ(upstream.pause_task().status(),
            proto::PauseTaskResponse::STATUS_OK);
  EXPECT_FALSE(upstream.pause_task().has_yield_screenshot());

  downstream.set_request_id("req_pause_2");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());
  delegate_->TakePauseCallback().Run(
      MakePauseTaskResponse(proto::PauseTaskResponse::STATUS_FAILED));

  ASSERT_EQ(session_.sent_messages().size(), 3u);
  EXPECT_EQ(session_.sent_messages()[2].task_id(), "server-task-7");
  EXPECT_EQ(session_.sent_messages()[2].request_id(), "req_pause_2");
  ASSERT_TRUE(session_.sent_messages()[2].has_pause_task());
  EXPECT_EQ(session_.sent_messages()[2].pause_task().status(),
            proto::PauseTaskResponse::STATUS_FAILED);
}

TEST_F(ActuationTransportHandlerTest, PauseTaskForwardsYieldScreenshot) {
  StartSessionTask(7, "server-task-7");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.set_request_id("req_pause_screenshot");
  downstream.mutable_pause_task()->set_reason(
      proto::PauseTaskRequest::YIELD_TO_USER);

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  ASSERT_TRUE(delegate_->last_pause_request().has_value());
  EXPECT_EQ(delegate_->last_pause_request()->reason(),
            proto::PauseTaskRequest::YIELD_TO_USER);

  proto::PauseTaskResponse response =
      MakePauseTaskResponse(proto::PauseTaskResponse::STATUS_OK);
  proto::YieldScreenshot* screenshot = response.mutable_yield_screenshot();
  screenshot->set_status(proto::YieldScreenshot::STATUS_OK);
  screenshot->set_format(proto::YieldScreenshot::IMAGE_FORMAT_WEBP);
  screenshot->set_width_px(1280);
  screenshot->set_height_px(720);
  proto::TabContextItemRef* item = screenshot->mutable_tab_context_item();
  item->set_encryption_scheme(
      proto::TabContextItemRef::ENCRYPTION_SCHEME_TAB_CONTEXT);
  item->set_container_id("container");
  item->set_item_id("item");
  delegate_->TakePauseCallback().Run(std::move(response));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  const auto& upstream = session_.sent_messages()[1];
  EXPECT_EQ(upstream.task_id(), "server-task-7");
  EXPECT_EQ(upstream.request_id(), "req_pause_screenshot");
  ASSERT_TRUE(upstream.has_pause_task());
  EXPECT_EQ(upstream.pause_task().status(),
            proto::PauseTaskResponse::STATUS_OK);
  ASSERT_TRUE(upstream.pause_task().has_yield_screenshot());
  const proto::YieldScreenshot& forwarded_screenshot =
      upstream.pause_task().yield_screenshot();
  EXPECT_EQ(forwarded_screenshot.status(), proto::YieldScreenshot::STATUS_OK);
  EXPECT_EQ(forwarded_screenshot.format(),
            proto::YieldScreenshot::IMAGE_FORMAT_WEBP);
  EXPECT_EQ(forwarded_screenshot.width_px(), 1280);
  EXPECT_EQ(forwarded_screenshot.height_px(), 720);
  ASSERT_TRUE(forwarded_screenshot.has_tab_context_item());
  const proto::TabContextItemRef& forwarded_item =
      forwarded_screenshot.tab_context_item();
  EXPECT_EQ(forwarded_item.encryption_scheme(),
            proto::TabContextItemRef::ENCRYPTION_SCHEME_TAB_CONTEXT);
  EXPECT_EQ(forwarded_item.container_id(), "container");
  EXPECT_EQ(forwarded_item.item_id(), "item");
}

TEST_F(ActuationTransportHandlerTest,
       PauseTaskRejectsUnownedOrPendingStartTask) {
  proto::ServerToBrowserPayload unowned;
  unowned.set_task_id("server-task-unowned");
  unowned.set_request_id("req_pause_unowned");
  unowned.mutable_pause_task()->set_reason(
      proto::PauseTaskRequest::USER_REQUESTED);

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      unowned.SerializeAsString());

  EXPECT_FALSE(delegate_->last_pause_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  EXPECT_EQ(session_.sent_messages()[0].task_id(), "server-task-unowned");
  EXPECT_EQ(session_.sent_messages()[0].request_id(), "req_pause_unowned");
  ASSERT_TRUE(session_.sent_messages()[0].has_task_stopped());
  EXPECT_EQ(session_.sent_messages()[0].task_stopped().reason(),
            proto::TaskStopped::TASK_NOT_FOUND);

  proto::ServerToBrowserPayload start_msg;
  start_msg.set_task_id("server-task-pending");
  start_msg.set_request_id("req_start_1");
  start_msg.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());

  proto::ServerToBrowserPayload pending_pause;
  pending_pause.set_task_id("server-task-pending");
  pending_pause.set_request_id("req_pause_pending");
  pending_pause.mutable_pause_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      pending_pause.SerializeAsString());

  EXPECT_FALSE(delegate_->last_pause_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_id(), "server-task-pending");
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_pause_pending");
  ASSERT_TRUE(session_.sent_messages()[1].has_pause_task());
  EXPECT_EQ(session_.sent_messages()[1].pause_task().status(),
            proto::PauseTaskResponse::STATUS_FAILED);
}

TEST_F(ActuationTransportHandlerTest,
       ResumeTaskForwardsOwnedTaskAndSendsResponse) {
  StartSessionTask(7, "server-task-7");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.set_request_id("req_resume_1");
  downstream.mutable_resume_task()->mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  ASSERT_TRUE(delegate_->last_resume_task_id().has_value());
  EXPECT_EQ(*delegate_->last_resume_task_id(), TaskId(7));
  ASSERT_TRUE(delegate_->last_resume_request().has_value());
  EXPECT_EQ(delegate_->last_resume_request()->observation_config().level(),
            proto::ObservationConfig::OBSERVATION_LEVEL_FULL);

  proto::ResumeTaskResponse resume_response;
  resume_response.set_status(proto::ResumeTaskResponse::STATUS_OK);
  resume_response.add_observations()->set_tab_id(42);
  delegate_->TakeResumeCallback().Run(std::move(resume_response));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  const auto& upstream = session_.sent_messages()[1];
  EXPECT_EQ(upstream.task_id(), "server-task-7");
  EXPECT_EQ(upstream.request_id(), "req_resume_1");
  ASSERT_TRUE(upstream.has_resume_task());
  EXPECT_EQ(upstream.resume_task().status(),
            proto::ResumeTaskResponse::STATUS_OK);
  ASSERT_EQ(upstream.resume_task().observations_size(), 1);
  EXPECT_EQ(upstream.resume_task().observations(0).tab_id(), 42);
}

TEST_F(ActuationTransportHandlerTest,
       ResumeTaskRejectsUnownedOrPendingStartTask) {
  proto::ServerToBrowserPayload unowned;
  unowned.set_task_id("server-task-unowned");
  unowned.set_request_id("req_resume_unowned");
  unowned.mutable_resume_task();

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      unowned.SerializeAsString());

  EXPECT_FALSE(delegate_->last_resume_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  EXPECT_EQ(session_.sent_messages()[0].task_id(), "server-task-unowned");
  EXPECT_EQ(session_.sent_messages()[0].request_id(), "req_resume_unowned");
  ASSERT_TRUE(session_.sent_messages()[0].has_task_stopped());
  EXPECT_EQ(session_.sent_messages()[0].task_stopped().reason(),
            proto::TaskStopped::TASK_NOT_FOUND);

  proto::ServerToBrowserPayload start_msg;
  start_msg.set_task_id("server-task-pending");
  start_msg.set_request_id("req_start_1");
  start_msg.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());

  proto::ServerToBrowserPayload pending_resume;
  pending_resume.set_task_id("server-task-pending");
  pending_resume.set_request_id("req_resume_pending");
  pending_resume.mutable_resume_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      pending_resume.SerializeAsString());

  EXPECT_FALSE(delegate_->last_resume_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_id(), "server-task-pending");
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_resume_pending");
  ASSERT_TRUE(session_.sent_messages()[1].has_resume_task());
  EXPECT_EQ(session_.sent_messages()[1].resume_task().status(),
            proto::ResumeTaskResponse::STATUS_FAILED);
}

TEST_F(ActuationTransportHandlerTest,
       ResolveYieldForwardsOwnedTaskAndSendsResponse) {
  StartSessionTask(7, "server-task-7");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-7");
  downstream.set_request_id("req_resolve_1");
  proto::ResolveYieldRequest* resolve_request =
      downstream.mutable_resolve_yield();
  resolve_request->set_yield_id("yield-uuid-1");
  resolve_request->mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  resolve_request->mutable_credential_selection()->set_opaque_choice_id(
      "choice-uuid-1");

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  ASSERT_TRUE(delegate_->last_resolve_yield_task_id().has_value());
  EXPECT_EQ(*delegate_->last_resolve_yield_task_id(), TaskId(7));
  ASSERT_TRUE(delegate_->last_resolve_yield_request().has_value());
  EXPECT_EQ(delegate_->last_resolve_yield_request()->yield_id(),
            "yield-uuid-1");
  EXPECT_EQ(
      delegate_->last_resolve_yield_request()->observation_config().level(),
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  ASSERT_TRUE(
      delegate_->last_resolve_yield_request()->has_credential_selection());
  EXPECT_EQ(delegate_->last_resolve_yield_request()
                ->credential_selection()
                .opaque_choice_id(),
            "choice-uuid-1");

  proto::ResolveYieldResponse resolve_response;
  resolve_response.set_status(proto::ResolveYieldResponse::STATUS_OK);
  proto::PerformActionsResponse* perform_actions =
      resolve_response.mutable_perform_actions();
  perform_actions->set_status(proto::PerformActionsResponse::STATUS_OK);
  perform_actions->set_action_status_code(0);
  perform_actions->add_extra_information("extra-info");
  perform_actions->add_observations()->set_tab_id(42);
  delegate_->TakeResolveYieldCallback().Run(std::move(resolve_response));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_payload_types()[1],
            stream_transport::PayloadType::kActuation);
  const auto& upstream = session_.sent_messages()[1];
  EXPECT_EQ(upstream.task_id(), "server-task-7");
  EXPECT_EQ(upstream.request_id(), "req_resolve_1");
  ASSERT_TRUE(upstream.has_resolve_yield());
  EXPECT_EQ(upstream.resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  ASSERT_TRUE(upstream.resolve_yield().has_perform_actions());
  EXPECT_EQ(upstream.resolve_yield().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  ASSERT_EQ(upstream.resolve_yield().perform_actions().extra_information_size(),
            1);
  EXPECT_EQ(upstream.resolve_yield().perform_actions().extra_information(0),
            "extra-info");
  ASSERT_EQ(upstream.resolve_yield().perform_actions().observations_size(), 1);
  EXPECT_EQ(upstream.resolve_yield().perform_actions().observations(0).tab_id(),
            42);
}

TEST_F(ActuationTransportHandlerTest,
       ResolveYieldRejectsUnownedOrPendingStartTask) {
  proto::ServerToBrowserPayload unowned;
  unowned.set_task_id("server-task-unowned");
  unowned.set_request_id("req_resolve_unowned");
  unowned.mutable_resolve_yield()->set_yield_id("yield-unowned");

  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      unowned.SerializeAsString());

  EXPECT_FALSE(delegate_->last_resolve_yield_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 1u);
  EXPECT_EQ(session_.sent_messages()[0].task_id(), "server-task-unowned");
  EXPECT_EQ(session_.sent_messages()[0].request_id(), "req_resolve_unowned");
  ASSERT_TRUE(session_.sent_messages()[0].has_task_stopped());
  EXPECT_EQ(session_.sent_messages()[0].task_stopped().reason(),
            proto::TaskStopped::TASK_NOT_FOUND);

  proto::ServerToBrowserPayload start_msg;
  start_msg.set_task_id("server-task-pending");
  start_msg.set_request_id("req_start_1");
  start_msg.mutable_start_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      start_msg.SerializeAsString());

  proto::ServerToBrowserPayload pending_resolve;
  pending_resolve.set_task_id("server-task-pending");
  pending_resolve.set_request_id("req_resolve_pending");
  pending_resolve.mutable_resolve_yield()->set_yield_id("yield-pending");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      pending_resolve.SerializeAsString());

  EXPECT_FALSE(delegate_->last_resolve_yield_task_id().has_value());
  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].task_id(), "server-task-pending");
  EXPECT_EQ(session_.sent_messages()[1].request_id(), "req_resolve_pending");
  ASSERT_TRUE(session_.sent_messages()[1].has_resolve_yield());
  EXPECT_EQ(session_.sent_messages()[1].resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  EXPECT_FALSE(
      session_.sent_messages()[1].resolve_yield().has_perform_actions());

  // Once `StartTask` completes, `ResolveYield` reaches `delegate_`.
  proto::StartTaskResponse start_response;
  start_response.set_status(proto::StartTaskResponse::STATUS_OK);
  delegate_->TakeStartCallback().Run(TaskId(9), std::move(start_response));

  pending_resolve.set_request_id("req_resolve_after_start");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      pending_resolve.SerializeAsString());
  ASSERT_TRUE(delegate_->last_resolve_yield_task_id().has_value());
  EXPECT_EQ(*delegate_->last_resolve_yield_task_id(), TaskId(9));
}

TEST_F(ActuationTransportHandlerTest,
       ResolveYieldErasesActiveTaskWhenTaskStoppedDuringResume) {
  StartSessionTask(7, "7");
  StartSessionTask(8, "8");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("7");
  downstream.set_request_id("req_resolve_task_went_away");
  downstream.mutable_resolve_yield()->set_yield_id("yield-7");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  proto::ResolveYieldResponse task_went_away_response;
  task_went_away_response.set_status(proto::ResolveYieldResponse::STATUS_OK);
  task_went_away_response.mutable_perform_actions()->set_status(
      proto::PerformActionsResponse::STATUS_TAB_DISCONNECTED);
  task_went_away_response.mutable_perform_actions()->set_action_status_code(
      static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));
  delegate_->TakeResolveYieldCallback().Run(std::move(task_went_away_response));

  // Subsequent `StopTask` for task 7 sees it already removed from
  // `active_tasks_` and does not invoke `delegate_->StopTask(TaskId(7))`.
  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("7");
  stop_msg.set_request_id("req_stop_after_task_went_away");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  EXPECT_TRUE(delegate_->stopped_task_ids().empty());

  downstream.set_task_id("8");
  downstream.set_request_id("req_resolve_user_navigated_away");
  downstream.mutable_resolve_yield()->set_yield_id("yield-8");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  proto::ResolveYieldResponse user_navigated_away_response;
  user_navigated_away_response.set_status(
      proto::ResolveYieldResponse::STATUS_OK);
  user_navigated_away_response.mutable_perform_actions()->set_status(
      proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  user_navigated_away_response.mutable_perform_actions()
      ->set_action_status_code(
          static_cast<int32_t>(mojom::ActionResultCode::kUserNavigatedAway));
  delegate_->TakeResolveYieldCallback().Run(
      std::move(user_navigated_away_response));

  stop_msg.set_task_id("8");
  stop_msg.set_request_id("req_stop_after_user_navigated_away");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  EXPECT_TRUE(delegate_->stopped_task_ids().empty());
}

TEST_F(ActuationTransportHandlerTest,
       ResolveYieldNotFoundAndNonTerminalFailureRetainActiveTask) {
  StartSessionTask(7, "7");

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("7");
  downstream.set_request_id("req_resolve_not_found");
  downstream.mutable_resolve_yield()->set_yield_id("stale-yield");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());

  proto::ResolveYieldResponse not_found_response;
  not_found_response.set_status(
      proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  delegate_->TakeResolveYieldCallback().Run(std::move(not_found_response));

  // A stale yield leaves task 7 active for subsequent `ResolveYield` calls.
  downstream.set_request_id("req_resolve_recoverable_fail");
  downstream.mutable_resolve_yield()->set_yield_id("active-yield");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      downstream.SerializeAsString());
  ASSERT_TRUE(delegate_->last_resolve_yield_task_id().has_value());
  EXPECT_EQ(*delegate_->last_resolve_yield_task_id(), TaskId(7));

  proto::ResolveYieldResponse recoverable_fail_response;
  recoverable_fail_response.set_status(proto::ResolveYieldResponse::STATUS_OK);
  recoverable_fail_response.mutable_perform_actions()->set_status(
      proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  recoverable_fail_response.mutable_perform_actions()->set_action_status_code(
      static_cast<int32_t>(mojom::ActionResultCode::kElementDisabled));
  delegate_->TakeResolveYieldCallback().Run(
      std::move(recoverable_fail_response));

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("7");
  stop_msg.set_request_id("req_stop_after_recoverable_resolve");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  EXPECT_EQ(delegate_->stopped_task_ids(), std::vector<TaskId>{TaskId(7)});
}

struct YieldRetentionTestCase {
  const char* name;
  proto::PerformActionsResponse::Status yield_status;
  bool is_agent_yield;
  const char* first_yield_id;
  const char* second_yield_id;
};

class ActuationTransportHandlerYieldRetentionTest
    : public ActuationTransportHandlerTest,
      public testing::WithParamInterface<YieldRetentionTestCase> {
 protected:
  static void SetYieldMetadata(proto::PerformActionsResponse* response,
                               bool is_agent_yield,
                               std::string_view yield_id,
                               std::optional<int64_t> expiration_sec) {
    if (is_agent_yield) {
      response->mutable_agent_yield()->set_yield_id(std::string(yield_id));
      if (expiration_sec) {
        response->mutable_agent_yield()->set_expiration_timestamp_sec(
            *expiration_sec);
      }
      return;
    }
    response->mutable_user_yield()->set_yield_id(std::string(yield_id));
    if (expiration_sec) {
      response->mutable_user_yield()->set_expiration_timestamp_sec(
          *expiration_sec);
    }
  }

  static const std::string& GetYieldId(
      const proto::PerformActionsResponse& response,
      bool is_agent_yield) {
    return is_agent_yield ? response.agent_yield().yield_id()
                          : response.user_yield().yield_id();
  }
};

TEST_P(ActuationTransportHandlerYieldRetentionTest,
       ActAndResolveYieldRetainActiveTask) {
  const YieldRetentionTestCase& tc = GetParam();
  StartSessionTask(7, "server-task-7");

  // First `PerformActions` yields.
  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-7");
  act_msg.set_request_id("req_act_1");
  act_msg.mutable_perform_actions()->add_actions()->mutable_wait();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      act_msg.SerializeAsString());

  proto::PerformActionsResponse yielded_response;
  yielded_response.set_status(tc.yield_status);
  SetYieldMetadata(&yielded_response, tc.is_agent_yield, tc.first_yield_id,
                   /*expiration_sec=*/12345);
  delegate_->TakeActCallback().Run(std::move(yielded_response));

  ASSERT_EQ(session_.sent_messages().size(), 2u);
  EXPECT_EQ(session_.sent_messages()[1].perform_actions().status(),
            tc.yield_status);
  EXPECT_EQ(GetYieldId(session_.sent_messages()[1].perform_actions(),
                       tc.is_agent_yield),
            tc.first_yield_id);

  // Task remains active so `ResolveYield` reaches `delegate_`, and a nested
  // yield inside `ResolveYieldResponse` also keeps it active.
  proto::ServerToBrowserPayload resolve_msg;
  resolve_msg.set_task_id("server-task-7");
  resolve_msg.set_request_id("req_resolve_1");
  resolve_msg.mutable_resolve_yield()->set_yield_id(tc.first_yield_id);
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      resolve_msg.SerializeAsString());
  ASSERT_TRUE(delegate_->last_resolve_yield_task_id().has_value());
  EXPECT_EQ(*delegate_->last_resolve_yield_task_id(), TaskId(7));
  ASSERT_TRUE(delegate_->last_resolve_yield_request().has_value());
  EXPECT_EQ(delegate_->last_resolve_yield_request()->yield_id(),
            tc.first_yield_id);

  proto::ResolveYieldResponse second_yield_response;
  second_yield_response.set_status(proto::ResolveYieldResponse::STATUS_OK);
  second_yield_response.mutable_perform_actions()->set_status(tc.yield_status);
  // Even if a terminal action_status_code were set alongside a yielded status,
  // the task must stay active.
  second_yield_response.mutable_perform_actions()->set_action_status_code(
      static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));
  SetYieldMetadata(second_yield_response.mutable_perform_actions(),
                   tc.is_agent_yield, tc.second_yield_id,
                   /*expiration_sec=*/std::nullopt);
  delegate_->TakeResolveYieldCallback().Run(std::move(second_yield_response));

  ASSERT_EQ(session_.sent_messages().size(), 3u);
  EXPECT_EQ(session_.sent_messages()[2].resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(
      session_.sent_messages()[2].resolve_yield().perform_actions().status(),
      tc.yield_status);
  EXPECT_EQ(
      GetYieldId(session_.sent_messages()[2].resolve_yield().perform_actions(),
                 tc.is_agent_yield),
      tc.second_yield_id);

  // Follow-up `ResolveYield` after the nested yield is also forwarded.
  proto::ServerToBrowserPayload followup_resolve_msg;
  followup_resolve_msg.set_task_id("server-task-7");
  followup_resolve_msg.set_request_id("req_resolve_2");
  followup_resolve_msg.mutable_resolve_yield()->set_yield_id(
      tc.second_yield_id);
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      followup_resolve_msg.SerializeAsString());
  ASSERT_TRUE(delegate_->last_resolve_yield_task_id().has_value());
  EXPECT_EQ(*delegate_->last_resolve_yield_task_id(), TaskId(7));
  ASSERT_TRUE(delegate_->last_resolve_yield_request().has_value());
  EXPECT_EQ(delegate_->last_resolve_yield_request()->yield_id(),
            tc.second_yield_id);

  proto::ResolveYieldResponse final_response;
  final_response.set_status(proto::ResolveYieldResponse::STATUS_OK);
  final_response.mutable_perform_actions()->set_status(
      proto::PerformActionsResponse::STATUS_OK);
  delegate_->TakeResolveYieldCallback().Run(std::move(final_response));

  ASSERT_EQ(session_.sent_messages().size(), 4u);
  EXPECT_EQ(session_.sent_messages()[3].resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(
      session_.sent_messages()[3].resolve_yield().perform_actions().status(),
      proto::PerformActionsResponse::STATUS_OK);

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-7");
  stop_msg.set_request_id("req_stop_after_yields");
  stop_msg.mutable_stop_task();
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      stop_msg.SerializeAsString());
  EXPECT_EQ(delegate_->stopped_task_ids(), std::vector<TaskId>{TaskId(7)});
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ActuationTransportHandlerYieldRetentionTest,
    testing::Values(
        YieldRetentionTestCase{
            .name = "YieldedToUser",
            .yield_status =
                proto::PerformActionsResponse::STATUS_YIELDED_TO_USER,
            .is_agent_yield = false,
            .first_yield_id = "yield-1",
            .second_yield_id = "yield-2",
        },
        YieldRetentionTestCase{
            .name = "YieldedToAgent",
            .yield_status =
                proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT,
            .is_agent_yield = true,
            .first_yield_id = "agent-yield-1",
            .second_yield_id = "agent-yield-2",
        }),
    [](const testing::TestParamInfo<YieldRetentionTestCase>& info) {
      return info.param.name;
    });

TEST_F(ActuationTransportHandlerTest,
       IgnoresInvalidPayloadOrNonActuationPayloadType) {
  handler_->OnMessage(stream_transport::PayloadType::kControl, "invalid_bytes");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      "\xFF\xFF\xFF\xFF");

  proto::ServerToBrowserPayload empty_command;
  empty_command.set_task_id("7");
  handler_->OnMessage(stream_transport::PayloadType::kActuation,
                      empty_command.SerializeAsString());

  EXPECT_FALSE(delegate_->last_start_request().has_value());
  EXPECT_FALSE(delegate_->last_stop_task_id().has_value());
  EXPECT_FALSE(delegate_->last_act_task_id().has_value());
  EXPECT_FALSE(delegate_->last_resolve_yield_task_id().has_value());
  EXPECT_TRUE(session_.sent_messages().empty());
}

TEST_F(ActuationTransportHandlerTest, StopsActiveSessionTasksOnDestruction) {
  FakeTransportSession session("session_teardown");
  std::vector<std::pair<TaskId, proto::StopTaskRequest::Reason>> stopped_tasks;

  class DestructionTrackingDelegate : public FakeActuationDelegate {
   public:
    explicit DestructionTrackingDelegate(
        std::vector<std::pair<TaskId, proto::StopTaskRequest::Reason>>&
            stopped_tasks)
        : stopped_tasks_(stopped_tasks) {}
    void StopTask(TaskId task_id,
                  const proto::StopTaskRequest& request,
                  StopTaskCallback callback) override {
      stopped_tasks_->emplace_back(task_id, request.reason());
      std::move(callback).Run(true);
    }

   private:
    const raw_ref<
        std::vector<std::pair<TaskId, proto::StopTaskRequest::Reason>>>
        stopped_tasks_;
  };

  auto delegate = std::make_unique<DestructionTrackingDelegate>(stopped_tasks);
  DestructionTrackingDelegate* raw_delegate = delegate.get();
  auto handler = std::make_unique<ActuationTransportHandler>(
      &session, std::move(delegate));

  auto send_start_task = [&](std::string_view external_task_id) {
    proto::ServerToBrowserPayload start_msg;
    start_msg.set_task_id(std::string(external_task_id));
    start_msg.mutable_start_task();
    handler->OnMessage(stream_transport::PayloadType::kActuation,
                       start_msg.SerializeAsString());
  };

  send_start_task("server-task-11");
  proto::StartTaskResponse response1;
  response1.set_status(proto::StartTaskResponse::STATUS_OK);
  raw_delegate->TakeStartCallback().Run(TaskId(11), std::move(response1));

  send_start_task("server-task-22");
  proto::StartTaskResponse response2;
  response2.set_status(proto::StartTaskResponse::STATUS_OK);
  raw_delegate->TakeStartCallback().Run(TaskId(22), std::move(response2));

  send_start_task("server-task-33");
  proto::StartTaskResponse response3;
  response3.set_status(proto::StartTaskResponse::STATUS_OK);
  raw_delegate->TakeStartCallback().Run(TaskId(33), std::move(response3));

  send_start_task("server-task-44");
  proto::StartTaskResponse failed_response;
  failed_response.set_status(
      proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
  raw_delegate->TakeStartCallback().Run(TaskId(), std::move(failed_response));
  EXPECT_EQ(session.sent_messages().back().task_id(), "server-task-44");

  proto::ServerToBrowserPayload stop_msg;
  stop_msg.set_task_id("server-task-11");
  stop_msg.mutable_stop_task();
  handler->OnMessage(stream_transport::PayloadType::kActuation,
                     stop_msg.SerializeAsString());
  EXPECT_EQ(stopped_tasks,
            (std::vector<std::pair<TaskId, proto::StopTaskRequest::Reason>>{
                {TaskId(11), proto::StopTaskRequest::REASON_UNSPECIFIED}}));

  stopped_tasks.clear();
  handler.reset();
  EXPECT_EQ(stopped_tasks,
            (std::vector<std::pair<TaskId, proto::StopTaskRequest::Reason>>{
                {TaskId(22), proto::StopTaskRequest::USER_CANCELLED},
                {TaskId(33), proto::StopTaskRequest::USER_CANCELLED}}));
}

TEST_F(ActuationTransportHandlerTest,
       StopsActiveTasksSafelyWhenStopTaskRunsPendingActCallback) {
  FakeTransportSession session("session_teardown_reentrant");
  std::vector<std::pair<TaskId, proto::StopTaskRequest::Reason>> stopped_tasks;

  class ReentrantStopDelegate : public FakeActuationDelegate {
   public:
    explicit ReentrantStopDelegate(
        std::vector<std::pair<TaskId, proto::StopTaskRequest::Reason>>&
            stopped_tasks)
        : stopped_tasks_(stopped_tasks) {}

    void StopTask(TaskId task_id,
                  const proto::StopTaskRequest& request,
                  StopTaskCallback callback) override {
      stopped_tasks_->emplace_back(task_id, request.reason());
      if (auto act_callback = TakeActCallback()) {
        proto::PerformActionsResponse response;
        response.set_status(
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
        response.set_action_status_code(
            static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));
        std::move(act_callback).Run(std::move(response));
      }
      std::move(callback).Run(true);
    }

   private:
    const raw_ref<
        std::vector<std::pair<TaskId, proto::StopTaskRequest::Reason>>>
        stopped_tasks_;
  };

  auto delegate = std::make_unique<ReentrantStopDelegate>(stopped_tasks);
  ReentrantStopDelegate* raw_delegate = delegate.get();
  auto handler = std::make_unique<ActuationTransportHandler>(
      &session, std::move(delegate));

  auto start_task = [&](int32_t id, std::string_view external_task_id) {
    proto::ServerToBrowserPayload start_msg;
    start_msg.set_task_id(std::string(external_task_id));
    start_msg.mutable_start_task();
    handler->OnMessage(stream_transport::PayloadType::kActuation,
                       start_msg.SerializeAsString());
    proto::StartTaskResponse response;
    response.set_status(proto::StartTaskResponse::STATUS_OK);
    raw_delegate->TakeStartCallback().Run(TaskId(id), std::move(response));
  };

  start_task(22, "server-task-22");
  start_task(33, "server-task-33");

  proto::ServerToBrowserPayload act_msg;
  act_msg.set_task_id("server-task-22");
  act_msg.set_request_id("req_act_22");
  act_msg.mutable_perform_actions();
  handler->OnMessage(stream_transport::PayloadType::kActuation,
                     act_msg.SerializeAsString());

  const size_t sent_before_teardown = session.sent_messages().size();
  handler.reset();

  EXPECT_EQ(stopped_tasks,
            (std::vector<std::pair<TaskId, proto::StopTaskRequest::Reason>>{
                {TaskId(22), proto::StopTaskRequest::USER_CANCELLED},
                {TaskId(33), proto::StopTaskRequest::USER_CANCELLED}}));
  // Teardown invalidates weak pointers before stopping tasks so synchronous
  // action cancellations do not send upstream replies on a dying session.
  EXPECT_EQ(session.sent_messages().size(), sent_before_teardown);
}

TEST_F(ActuationTransportHandlerTest,
       ExpectedTypeUrlMatchesServerToBrowserPayload) {
  EXPECT_EQ(stream_transport::ExpectedTypeUrl(
                stream_transport::PayloadType::kActuation),
            base::StrCat({stream_transport::kTypeUrlPrefix,
                          proto::ServerToBrowserPayload().GetTypeName()}));
}

}  // namespace
}  // namespace actor
