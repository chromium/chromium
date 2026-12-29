// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_actuator/internal/task_ingress_transport_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/types/expected.h"
#include "components/browser_actuator/internal/proto/task_ingress.pb.h"
#include "components/browser_actuator/internal/task_ingress_transport_handler_factory.h"
#include "components/stream_transport/public/buildflags.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/payload_type_mapping.h"
#include "components/stream_transport/public/transport_session.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
#include "base/base64.h"
#include "base/values.h"
#include "components/browser_actuator/public/proto/auto_password_change.pb.h"
#include "components/browser_actuator/public/proto/debug_task.pb.h"
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

namespace browser_actuator {
namespace {

using ::testing::_;
using ::testing::StrictMock;

class FakeTransportSession : public stream_transport::TransportSession {
 public:
  explicit FakeTransportSession(std::string_view session_id = "test-session")
      : session_id_(session_id) {}
  ~FakeTransportSession() override = default;

  // stream_transport::TransportSession:
  std::string_view GetSessionId() const override { return session_id_; }

  base::expected<void, stream_transport::SendUpstreamMessageError>
  SendUpstreamMessage(stream_transport::PayloadType payload_type,
                      const google::protobuf::MessageLite& message) override {
    return base::ok();
  }

  void OnWakeMessage(stream_transport::PayloadType payload_type,
                     std::string_view serialized_payload) override {}

  void Close() override { closed_ = true; }

  bool closed() const { return closed_; }

 private:
  std::string session_id_;
  bool closed_ = false;
};

class MockTaskIngressEventDelegate : public TaskIngressEventDelegate {
 public:
  // TaskIngressEventDelegate:
  MOCK_METHOD(void, OnTaskStartedEvent, (), (override));
  MOCK_METHOD(void, OnWorklogUpdateEvent, (std::string_view), (override));
  MOCK_METHOD(void,
              OnTaskCompletedEvent,
              (TaskCompletionStatus, std::string_view),
              (override));
  MOCK_METHOD(void, DetachForShutdown, (), (override));

  base::WeakPtr<MockTaskIngressEventDelegate> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockTaskIngressEventDelegate> weak_ptr_factory_{this};
};

class TaskIngressTransportHandlerTest : public ::testing::Test {
 protected:
  FakeTransportSession session_;
  StrictMock<MockTaskIngressEventDelegate> delegate_;
};

TEST_F(TaskIngressTransportHandlerTest, ExpectedTypeUrlMatchesProtoTypeName) {
  TaskIngressDownstreamPayload payload;
  std::string expected =
      base::StrCat({stream_transport::kTypeUrlPrefix, payload.GetTypeName()});
  EXPECT_EQ(stream_transport::ExpectedTypeUrl(
                stream_transport::PayloadType::kTaskIngress),
            expected);
}

TEST_F(TaskIngressTransportHandlerTest, IgnoresNonTaskIngressPayloadType) {
  TaskIngressTransportHandler handler(&session_, delegate_.GetWeakPtr());

  TaskIngressDownstreamPayload payload;
  payload.mutable_task_started();
  std::string serialized = payload.SerializeAsString();

  handler.OnMessage(stream_transport::PayloadType::kControl, serialized);
  EXPECT_FALSE(session_.closed());
}

TEST_F(TaskIngressTransportHandlerTest, IgnoresMalformedPayload) {
  TaskIngressTransportHandler handler(&session_, delegate_.GetWeakPtr());

  handler.OnMessage(stream_transport::PayloadType::kTaskIngress,
                    "not-a-valid-proto");
  EXPECT_FALSE(session_.closed());
}

TEST_F(TaskIngressTransportHandlerTest, IgnoresEventNotSet) {
  TaskIngressTransportHandler handler(&session_, delegate_.GetWeakPtr());

  TaskIngressDownstreamPayload payload;
  std::string serialized = payload.SerializeAsString();

  handler.OnMessage(stream_transport::PayloadType::kTaskIngress, serialized);
  EXPECT_FALSE(session_.closed());
}

TEST_F(TaskIngressTransportHandlerTest, DispatchesTaskStartedEvent) {
  TaskIngressTransportHandler handler(&session_, delegate_.GetWeakPtr());

  TaskIngressDownstreamPayload payload;
  payload.mutable_task_started();
  std::string serialized = payload.SerializeAsString();

  EXPECT_CALL(delegate_, OnTaskStartedEvent());
  handler.OnMessage(stream_transport::PayloadType::kTaskIngress, serialized);
  EXPECT_FALSE(session_.closed());
}

TEST_F(TaskIngressTransportHandlerTest, DispatchesWorklogUpdateEvent) {
  TaskIngressTransportHandler handler(&session_, delegate_.GetWeakPtr());

  TaskIngressDownstreamPayload payload;
  payload.mutable_worklog_update()->set_step_description("Navigating to page");
  std::string serialized = payload.SerializeAsString();

  EXPECT_CALL(delegate_,
              OnWorklogUpdateEvent(std::string_view("Navigating to page")));
  handler.OnMessage(stream_transport::PayloadType::kTaskIngress, serialized);
  EXPECT_FALSE(session_.closed());
}

TEST_F(TaskIngressTransportHandlerTest,
       DispatchesTaskCompletedEventWithoutClosingSession) {
  TaskIngressTransportHandler handler(&session_, delegate_.GetWeakPtr());

  TaskIngressDownstreamPayload payload;
  TaskCompletedEvent* completed = payload.mutable_task_completed();
  completed->set_status(TASK_COMPLETION_STATUS_SUCCEEDED);
  completed->set_error_message("Diagnostic detail");
  std::string serialized = payload.SerializeAsString();

  EXPECT_CALL(delegate_,
              OnTaskCompletedEvent(TASK_COMPLETION_STATUS_SUCCEEDED,
                                   std::string_view("Diagnostic detail")));
  handler.OnMessage(stream_transport::PayloadType::kTaskIngress, serialized);

  // Session must NOT be closed by the handler per Design Doc Section 5.2.
  EXPECT_FALSE(session_.closed());
}

TEST_F(TaskIngressTransportHandlerTest, ToleratesExpiredDelegateWeakPtr) {
  auto local_delegate =
      std::make_unique<StrictMock<MockTaskIngressEventDelegate>>();
  TaskIngressTransportHandler handler(&session_, local_delegate->GetWeakPtr());
  local_delegate.reset();

  TaskIngressDownstreamPayload payload;
  payload.mutable_task_started();
  std::string serialized = payload.SerializeAsString();

  // No crash or call when delegate is expired.
  handler.OnMessage(stream_transport::PayloadType::kTaskIngress, serialized);
  EXPECT_FALSE(session_.closed());
}

class TaskIngressTransportHandlerFactoryTest : public ::testing::Test {
 protected:
  StrictMock<MockTaskIngressEventDelegate> delegate_;
  TaskIngressTransportHandlerFactory factory_;
};

TEST_F(TaskIngressTransportHandlerFactoryTest, FactoryMetadata) {
  EXPECT_EQ(factory_.GetFactoryId(), stream_transport::FactoryId::kTaskIngress);
  EXPECT_THAT(
      factory_.GetSupportedPayloadTypes(),
      ::testing::ElementsAre(stream_transport::PayloadType::kTaskIngress));
}

TEST_F(TaskIngressTransportHandlerFactoryTest, OnNewSessionNullSession) {
  EXPECT_EQ(factory_.OnNewSession(nullptr), nullptr);
}

TEST_F(TaskIngressTransportHandlerFactoryTest, OnNewSessionUnknownSession) {
  FakeTransportSession session("unknown-session");
  EXPECT_EQ(factory_.OnNewSession(&session), nullptr);
}

TEST_F(TaskIngressTransportHandlerFactoryTest, OnNewSessionExpiredDelegate) {
  FakeTransportSession session("expired-session");
  auto local_delegate =
      std::make_unique<StrictMock<MockTaskIngressEventDelegate>>();
  factory_.RegisterSessionClient(session.GetSessionId(),
                                 local_delegate->GetWeakPtr());
  local_delegate.reset();

  EXPECT_EQ(factory_.OnNewSession(&session), nullptr);
}

TEST_F(TaskIngressTransportHandlerFactoryTest,
       OnNewSessionCreatesHandlerAndRoutesEvents) {
  FakeTransportSession session("active-session");
  factory_.RegisterSessionClient(session.GetSessionId(),
                                 delegate_.GetWeakPtr());

  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory_.OnNewSession(&session);
  ASSERT_NE(handler, nullptr);

  TaskIngressDownstreamPayload payload;
  payload.mutable_task_started();
  EXPECT_CALL(delegate_, OnTaskStartedEvent());
  handler->OnMessage(stream_transport::PayloadType::kTaskIngress,
                     payload.SerializeAsString());
}

TEST_F(TaskIngressTransportHandlerFactoryTest, UnregisterSessionClient) {
  FakeTransportSession session("active-session");
  factory_.RegisterSessionClient(session.GetSessionId(),
                                 delegate_.GetWeakPtr());
  factory_.UnregisterSessionClient(session.GetSessionId());

  EXPECT_EQ(factory_.OnNewSession(&session), nullptr);
}

TEST_F(TaskIngressTransportHandlerFactoryTest, DetachAllClients) {
  FakeTransportSession session("active-session");
  factory_.RegisterSessionClient(session.GetSessionId(),
                                 delegate_.GetWeakPtr());
  factory_.TrackClient(delegate_.GetWeakPtr());

  EXPECT_CALL(delegate_, DetachForShutdown());
  factory_.DetachAllClients();

  // Subsequent session lookup should also return nullptr since
  // `session_clients_` was cleared.
  EXPECT_EQ(factory_.OnNewSession(&session), nullptr);
}

TEST_F(TaskIngressTransportHandlerFactoryTest,
       DetachAllClientsIgnoresExpiredClient) {
  auto local_delegate =
      std::make_unique<StrictMock<MockTaskIngressEventDelegate>>();
  factory_.TrackClient(local_delegate->GetWeakPtr());
  local_delegate.reset();

  // No crash or unexpected calls when detaching with an expired weak pointer.
  factory_.DetachAllClients();
}

TEST_F(TaskIngressTransportHandlerFactoryTest,
       TrackClientDeduplicatesRegistrations) {
  // Calling `TrackClient()` multiple times with the same delegate should only
  // result in a single `DetachForShutdown()` invocation.
  factory_.TrackClient(delegate_.GetWeakPtr());
  factory_.TrackClient(delegate_.GetWeakPtr());
  factory_.TrackClient(nullptr);

  EXPECT_CALL(delegate_, DetachForShutdown()).Times(1);
  factory_.DetachAllClients();
}

TEST_F(TaskIngressTransportHandlerFactoryTest,
       DestructorDetachesTrackedClients) {
  auto local_factory = std::make_unique<TaskIngressTransportHandlerFactory>();
  base::WeakPtr<TaskIngressTransportHandlerFactory> factory_weak_ptr =
      local_factory->GetWeakPtr();
  local_factory->TrackClient(delegate_.GetWeakPtr());

  EXPECT_CALL(delegate_, DetachForShutdown());
  local_factory.reset();

  EXPECT_FALSE(factory_weak_ptr);
}

#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
TEST_F(TaskIngressTransportHandlerFactoryTest,
       DecodePayloadForDiagnosticsUpstreamStartTaskWithAutoPasswordChange) {
  AutoPasswordChangeTaskPayload apc_payload;
  apc_payload.set_change_password_url(
      "https://example.com/.well-known/change-password");
  apc_payload.set_domain("example.com");

  TaskIngressUpstreamPayload upstream;
  StartTaskCommand* cmd = upstream.mutable_start_task();
  cmd->set_use_case(TASK_USE_CASE_AUTO_PASSWORD_CHANGE);
  cmd->set_client_id("test-client-guid");
  cmd->set_tab_id(42);
  cmd->set_execution_mode(TASK_EXECUTION_MODE_HEADLESS);
  cmd->mutable_feature_payload()->set_type_url(base::StrCat(
      {stream_transport::kTypeUrlPrefix, apc_payload.GetTypeName()}));
  cmd->mutable_feature_payload()->set_value(apc_payload.SerializeAsString());

  std::optional<base::DictValue> decoded = factory_.DecodePayloadForDiagnostics(
      stream_transport::PayloadType::kTaskIngress,
      stream_transport::MessageDirection::kUpstream,
      base::StrCat({stream_transport::kTypeUrlPrefix, upstream.GetTypeName()}),
      upstream.SerializeAsString());
  ASSERT_TRUE(decoded.has_value());

  const base::DictValue* start_task = decoded->FindDict("start_task");
  ASSERT_NE(start_task, nullptr);
  EXPECT_EQ(start_task->FindStr("use_case"),
            "TASK_USE_CASE_AUTO_PASSWORD_CHANGE");
  EXPECT_EQ(start_task->FindStr("client_id"), "test-client-guid");
  EXPECT_EQ(start_task->FindInt("tab_id"), 42);
  EXPECT_EQ(start_task->FindStr("execution_mode"),
            "TASK_EXECUTION_MODE_HEADLESS");

  const base::DictValue* feature_payload =
      start_task->FindDict("feature_payload");
  ASSERT_NE(feature_payload, nullptr);
  EXPECT_EQ(
      feature_payload->FindStr("type_url"),
      "type.googleapis.com/browser_actuator.AutoPasswordChangeTaskPayload");
  const base::DictValue* feature_value = feature_payload->FindDict("value");
  ASSERT_NE(feature_value, nullptr);
  EXPECT_EQ(feature_value->FindStr("change_password_url"),
            "https://example.com/.well-known/change-password");
  EXPECT_EQ(feature_value->FindStr("domain"), "example.com");
}

TEST_F(TaskIngressTransportHandlerFactoryTest,
       DecodePayloadForDiagnosticsUpstreamStartTaskWithEmptyTypeUrls) {
  AutoPasswordChangeTaskPayload apc_payload;
  apc_payload.set_domain("example.org");

  TaskIngressUpstreamPayload upstream;
  StartTaskCommand* cmd = upstream.mutable_start_task();
  cmd->set_use_case(TASK_USE_CASE_AUTO_PASSWORD_CHANGE);
  cmd->set_client_id("client-empty-type-url");
  cmd->mutable_feature_payload()->set_value(apc_payload.SerializeAsString());

  std::optional<base::DictValue> decoded = factory_.DecodePayloadForDiagnostics(
      stream_transport::PayloadType::kTaskIngress,
      stream_transport::MessageDirection::kUpstream, /*type_url=*/"",
      upstream.SerializeAsString());
  ASSERT_TRUE(decoded.has_value());

  EXPECT_EQ(
      decoded->FindStrByDottedPath("start_task.feature_payload.value.domain"),
      "example.org");
}

TEST_F(TaskIngressTransportHandlerFactoryTest,
       DecodePayloadForDiagnosticsUpstreamStartTaskWithDebugTaskPayload) {
  DebugTaskPayload debug_payload;
  debug_payload.set_prompt("Check the status page");
  debug_payload.set_title("Status check");
  debug_payload.add_allowed_origins("https://example.com");
  debug_payload.add_allowed_origins("https://status.example.com");
  debug_payload.set_backend_config_override("staging_v2");
  (*debug_payload.mutable_experiment_flag_overrides())["flag_a"] = "true";
  (*debug_payload.mutable_experiment_flag_overrides())["flag_b"] = "42";

  TaskIngressUpstreamPayload upstream;
  StartTaskCommand* cmd = upstream.mutable_start_task();
  cmd->set_use_case(TASK_USE_CASE_DEBUG);
  cmd->set_client_id("debug-client-guid");
  cmd->set_execution_mode(TASK_EXECUTION_MODE_HEADED);
  cmd->mutable_feature_payload()->set_type_url(base::StrCat(
      {stream_transport::kTypeUrlPrefix, debug_payload.GetTypeName()}));
  cmd->mutable_feature_payload()->set_value(debug_payload.SerializeAsString());

  std::optional<base::DictValue> decoded = factory_.DecodePayloadForDiagnostics(
      stream_transport::PayloadType::kTaskIngress,
      stream_transport::MessageDirection::kUpstream,
      base::StrCat({stream_transport::kTypeUrlPrefix, upstream.GetTypeName()}),
      upstream.SerializeAsString());
  ASSERT_TRUE(decoded.has_value());

  const base::DictValue* start_task = decoded->FindDict("start_task");
  ASSERT_NE(start_task, nullptr);
  EXPECT_EQ(start_task->FindStr("use_case"), "TASK_USE_CASE_DEBUG");
  EXPECT_EQ(start_task->FindStr("client_id"), "debug-client-guid");
  EXPECT_EQ(start_task->FindStr("execution_mode"),
            "TASK_EXECUTION_MODE_HEADED");

  const base::DictValue* feature_payload =
      start_task->FindDict("feature_payload");
  ASSERT_NE(feature_payload, nullptr);
  EXPECT_EQ(feature_payload->FindStr("type_url"),
            "type.googleapis.com/browser_actuator.DebugTaskPayload");
  const base::DictValue* feature_value = feature_payload->FindDict("value");
  ASSERT_NE(feature_value, nullptr);
  EXPECT_EQ(feature_value->FindStr("prompt"), "Check the status page");
  EXPECT_EQ(feature_value->FindStr("title"), "Status check");
  const base::ListValue* allowed_origins =
      feature_value->FindList("allowed_origins");
  ASSERT_NE(allowed_origins, nullptr);
  ASSERT_EQ(allowed_origins->size(), 2u);
  EXPECT_EQ((*allowed_origins)[0].GetString(), "https://example.com");
  EXPECT_EQ((*allowed_origins)[1].GetString(), "https://status.example.com");
  EXPECT_EQ(feature_value->FindStr("backend_config_override"), "staging_v2");
  const base::DictValue* flag_overrides =
      feature_value->FindDict("experiment_flag_overrides");
  ASSERT_NE(flag_overrides, nullptr);
  EXPECT_EQ(flag_overrides->FindStr("flag_a"), "true");
  EXPECT_EQ(flag_overrides->FindStr("flag_b"), "42");
}

TEST_F(TaskIngressTransportHandlerFactoryTest,
       DecodePayloadForDiagnosticsUpstreamStartTaskWithDebugEmptyTypeUrl) {
  DebugTaskPayload debug_payload;
  debug_payload.set_prompt("Fallback prompt");

  TaskIngressUpstreamPayload upstream;
  StartTaskCommand* cmd = upstream.mutable_start_task();
  cmd->set_use_case(TASK_USE_CASE_DEBUG);
  cmd->set_client_id("debug-empty-type-url");
  cmd->mutable_feature_payload()->set_value(debug_payload.SerializeAsString());

  std::optional<base::DictValue> decoded = factory_.DecodePayloadForDiagnostics(
      stream_transport::PayloadType::kTaskIngress,
      stream_transport::MessageDirection::kUpstream, /*type_url=*/"",
      upstream.SerializeAsString());
  ASSERT_TRUE(decoded.has_value());

  EXPECT_EQ(
      decoded->FindStrByDottedPath("start_task.feature_payload.value.prompt"),
      "Fallback prompt");
}

TEST_F(
    TaskIngressTransportHandlerFactoryTest,
    DecodePayloadForDiagnosticsUpstreamFallsBackToBase64ForUnknownOrMalformedFeaturePayload) {
  // 1. Unknown feature_payload type_url keeps Base64 fallback while preserving
  // outer StartTaskCommand decoding.
  {
    TaskIngressUpstreamPayload upstream;
    StartTaskCommand* cmd = upstream.mutable_start_task();
    cmd->set_use_case(TASK_USE_CASE_AUTO_PASSWORD_CHANGE);
    cmd->set_client_id("client-unknown-any");
    cmd->mutable_feature_payload()->set_type_url(
        "type.googleapis.com/other.CustomTaskPayload");
    cmd->mutable_feature_payload()->set_value("opaque-custom-bytes");

    std::optional<base::DictValue> decoded =
        factory_.DecodePayloadForDiagnostics(
            stream_transport::PayloadType::kTaskIngress,
            stream_transport::MessageDirection::kUpstream, /*type_url=*/"",
            upstream.SerializeAsString());
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->FindStrByDottedPath("start_task.client_id"),
              "client-unknown-any");
    EXPECT_EQ(decoded->FindStrByDottedPath("start_task.feature_payload.value"),
              base::Base64Encode("opaque-custom-bytes"));
  }

  // 2. Malformed AutoPasswordChangeTaskPayload bytes keep Base64 fallback.
  {
    TaskIngressUpstreamPayload upstream;
    StartTaskCommand* cmd = upstream.mutable_start_task();
    cmd->set_use_case(TASK_USE_CASE_AUTO_PASSWORD_CHANGE);
    cmd->mutable_feature_payload()->set_type_url(
        "type.googleapis.com/browser_actuator.AutoPasswordChangeTaskPayload");
    cmd->mutable_feature_payload()->set_value("not-a-valid-proto");

    std::optional<base::DictValue> decoded =
        factory_.DecodePayloadForDiagnostics(
            stream_transport::PayloadType::kTaskIngress,
            stream_transport::MessageDirection::kUpstream, /*type_url=*/"",
            upstream.SerializeAsString());
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->FindStrByDottedPath("start_task.feature_payload.value"),
              base::Base64Encode("not-a-valid-proto"));
  }

  // 2b. Malformed DebugTaskPayload bytes keep Base64 fallback.
  {
    TaskIngressUpstreamPayload upstream;
    StartTaskCommand* cmd = upstream.mutable_start_task();
    cmd->set_use_case(TASK_USE_CASE_DEBUG);
    cmd->mutable_feature_payload()->set_type_url(
        "type.googleapis.com/browser_actuator.DebugTaskPayload");
    cmd->mutable_feature_payload()->set_value("not-a-valid-debug-proto");

    std::optional<base::DictValue> decoded =
        factory_.DecodePayloadForDiagnostics(
            stream_transport::PayloadType::kTaskIngress,
            stream_transport::MessageDirection::kUpstream, /*type_url=*/"",
            upstream.SerializeAsString());
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->FindStrByDottedPath("start_task.feature_payload.value"),
              base::Base64Encode("not-a-valid-debug-proto"));
  }

  // 3. Empty feature_payload type_url with unspecified use_case does not guess
  // AutoPasswordChangeTaskPayload.
  {
    AutoPasswordChangeTaskPayload apc_payload;
    apc_payload.set_domain("example.com");
    std::string serialized_apc = apc_payload.SerializeAsString();

    TaskIngressUpstreamPayload upstream;
    StartTaskCommand* cmd = upstream.mutable_start_task();
    cmd->set_use_case(TASK_USE_CASE_UNSPECIFIED);
    cmd->mutable_feature_payload()->set_value(serialized_apc);

    std::optional<base::DictValue> decoded =
        factory_.DecodePayloadForDiagnostics(
            stream_transport::PayloadType::kTaskIngress,
            stream_transport::MessageDirection::kUpstream, /*type_url=*/"",
            upstream.SerializeAsString());
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->FindDictByDottedPath("start_task.feature_payload.value"),
              nullptr);
    EXPECT_EQ(decoded->FindStrByDottedPath("start_task.feature_payload.value"),
              base::Base64Encode(serialized_apc));
  }
}

TEST_F(TaskIngressTransportHandlerFactoryTest,
       DecodePayloadForDiagnosticsDownstreamEvents) {
  // 1. TaskStartedEvent with explicit ExpectedTypeUrl.
  {
    TaskIngressDownstreamPayload downstream;
    downstream.mutable_task_started();

    std::optional<base::DictValue> decoded =
        factory_.DecodePayloadForDiagnostics(
            stream_transport::PayloadType::kTaskIngress,
            stream_transport::MessageDirection::kDownstream,
            stream_transport::ExpectedTypeUrl(
                stream_transport::PayloadType::kTaskIngress),
            downstream.SerializeAsString());
    ASSERT_TRUE(decoded.has_value());
    EXPECT_NE(decoded->FindDict("task_started"), nullptr);
  }

  // 2. WorklogUpdate with empty type_url.
  {
    TaskIngressDownstreamPayload downstream;
    downstream.mutable_worklog_update()->set_step_description(
        "Navigating to password settings");

    std::optional<base::DictValue> decoded =
        factory_.DecodePayloadForDiagnostics(
            stream_transport::PayloadType::kTaskIngress,
            stream_transport::MessageDirection::kDownstream, /*type_url=*/"",
            downstream.SerializeAsString());
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->FindStrByDottedPath("worklog_update.step_description"),
              "Navigating to password settings");
  }

  // 3. TaskCompletedEvent.
  {
    TaskIngressDownstreamPayload downstream;
    TaskCompletedEvent* completed = downstream.mutable_task_completed();
    completed->set_status(TASK_COMPLETION_STATUS_FAILED);
    completed->set_error_message("Task timed out");

    std::optional<base::DictValue> decoded =
        factory_.DecodePayloadForDiagnostics(
            stream_transport::PayloadType::kTaskIngress,
            stream_transport::MessageDirection::kDownstream,
            stream_transport::ExpectedTypeUrl(
                stream_transport::PayloadType::kTaskIngress),
            downstream.SerializeAsString());
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->FindStrByDottedPath("task_completed.status"),
              "TASK_COMPLETION_STATUS_FAILED");
    EXPECT_EQ(decoded->FindStrByDottedPath("task_completed.error_message"),
              "Task timed out");
  }
}

TEST_F(TaskIngressTransportHandlerFactoryTest,
       DecodePayloadForDiagnosticsRejectsMismatchedOrMalformedInputs) {
  TaskIngressDownstreamPayload downstream;
  downstream.mutable_task_started();
  std::string serialized_downstream = downstream.SerializeAsString();

  TaskIngressUpstreamPayload upstream;
  upstream.mutable_start_task()->set_client_id("client-1");
  std::string serialized_upstream = upstream.SerializeAsString();

  // Unsupported PayloadType.
  EXPECT_EQ(factory_.DecodePayloadForDiagnostics(
                stream_transport::PayloadType::kControl,
                stream_transport::MessageDirection::kDownstream,
                /*type_url=*/"", serialized_downstream),
            std::nullopt);
  EXPECT_EQ(factory_.DecodePayloadForDiagnostics(
                stream_transport::PayloadType::kActuation,
                stream_transport::MessageDirection::kUpstream, /*type_url=*/"",
                serialized_upstream),
            std::nullopt);

  // Mismatched type_url for downstream and upstream (including swapped
  // direction type_url and missing kTypeUrlPrefix).
  EXPECT_EQ(
      factory_.DecodePayloadForDiagnostics(
          stream_transport::PayloadType::kTaskIngress,
          stream_transport::MessageDirection::kDownstream,
          "type.googleapis.com/browser_actuator.TaskIngressUpstreamPayload",
          serialized_downstream),
      std::nullopt);
  EXPECT_EQ(factory_.DecodePayloadForDiagnostics(
                stream_transport::PayloadType::kTaskIngress,
                stream_transport::MessageDirection::kUpstream,
                stream_transport::ExpectedTypeUrl(
                    stream_transport::PayloadType::kTaskIngress),
                serialized_upstream),
            std::nullopt);
  EXPECT_EQ(
      factory_.DecodePayloadForDiagnostics(
          stream_transport::PayloadType::kTaskIngress,
          stream_transport::MessageDirection::kUpstream,
          "browser_actuator.TaskIngressUpstreamPayload", serialized_upstream),
      std::nullopt);

  // Malformed serialized protobuf bytes.
  EXPECT_EQ(factory_.DecodePayloadForDiagnostics(
                stream_transport::PayloadType::kTaskIngress,
                stream_transport::MessageDirection::kDownstream,
                /*type_url=*/"", "not-a-valid-proto"),
            std::nullopt);
  EXPECT_EQ(factory_.DecodePayloadForDiagnostics(
                stream_transport::PayloadType::kTaskIngress,
                stream_transport::MessageDirection::kUpstream, /*type_url=*/"",
                "not-a-valid-proto"),
            std::nullopt);
}
#else
TEST_F(TaskIngressTransportHandlerFactoryTest,
       DecodePayloadForDiagnosticsReturnsNulloptWhenDisabled) {
  TaskIngressDownstreamPayload downstream;
  downstream.mutable_task_started();
  EXPECT_EQ(factory_.DecodePayloadForDiagnostics(
                stream_transport::PayloadType::kTaskIngress,
                stream_transport::MessageDirection::kDownstream,
                /*type_url=*/"", downstream.SerializeAsString()),
            std::nullopt);
}
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

}  // namespace
}  // namespace browser_actuator
