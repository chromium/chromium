// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/client_session_start_recorder.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/sharing_message/proto/actuator_downstream_message.pb.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "components/stream_transport/internal/transport_handler_factory_registry_impl.h"
#include "components/stream_transport/internal/transport_message_observer.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_handler.h"
#include "components/stream_transport/public/transport_handler_factory.h"
#include "components/stream_transport/public/transport_session.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace stream_transport {
namespace {

class FakeTransportSession : public TransportSession {
 public:
  explicit FakeTransportSession(std::string session_id)
      : session_id_(std::move(session_id)) {}
  ~FakeTransportSession() override = default;

  std::string_view GetSessionId() const override { return session_id_; }
  base::expected<void, SendUpstreamMessageError> SendUpstreamMessage(
      PayloadType payload_type,
      const google::protobuf::MessageLite& message) override {
    return base::ok();
  }
  void OnWakeMessage(PayloadType payload_type,
                     std::string_view serialized_payload) override {}
  void Close() override {}

 private:
  std::string session_id_;
};

class FakeDecodingHandlerFactory : public TransportHandlerFactory {
 public:
  FactoryId GetFactoryId() const override { return FactoryId::kActuation; }
  std::vector<PayloadType> GetSupportedPayloadTypes() const override {
    return {PayloadType::kActuation};
  }
  std::unique_ptr<TransportHandler> OnNewSession(
      TransportSession* session) override {
    return nullptr;
  }
  std::optional<base::DictValue> DecodePayloadForDiagnostics(
      PayloadType payload_type, MessageDirection direction,
      std::string_view type_url,
      std::string_view serialized_payload) const override {
    ++decode_calls_;
    base::DictValue dict;
    dict.Set("raw", std::string(serialized_payload));
    return dict;
  }

  int decode_calls() const { return decode_calls_; }

 private:
  mutable int decode_calls_ = 0;
};

browser_actuator::ActuatorUpstreamMessage MakeUpstreamMessage(
    std::string_view session_id, int64_t seq,
    browser_actuator::ActuatorUpstreamPayloadType payload_type =
        browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_ACTUATION,
    std::string_view payload_value = "") {
  browser_actuator::ActuatorUpstreamMessage msg;
  msg.set_session_id(std::string(session_id));
  msg.set_client_sequence_number(seq);
  if (!payload_value.empty()) {
    auto* tp = msg.add_typed_payloads();
    tp->set_payload_type(payload_type);
    tp->mutable_proto_payload()->set_value(std::string(payload_value));
  }
  return msg;
}

TEST(ClientSessionStartRecorderTest, RecordsPendingThenGraduatedStart) {
  FakeDecodingHandlerFactory decoding_factory;
  TransportHandlerFactoryRegistryImpl registry;
  registry.RegisterFactory(&decoding_factory);

  ClientSessionStartRecorder recorder(&registry);

  // Dispatch seq=1 before session registration.
  recorder.OnUpstreamMessage(
      "client_s1",
      MakeUpstreamMessage(
          "client_s1", /*seq=*/1,
          browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_ACTUATION,
          "start_payload"),
      /*http_response_code=*/0);

  std::vector<ClientSessionStartSnapshot> pending =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(pending.size(), 1u);
  EXPECT_EQ(pending[0].session_id, "client_s1");
  EXPECT_EQ(pending[0].status, ClientSessionStartStatus::kPending);
  EXPECT_EQ(pending[0].http_response_code, 0);
  EXPECT_FALSE(pending[0].completed_wall_time.has_value());
  ASSERT_EQ(pending[0].events.size(), 1u);
  EXPECT_FALSE(pending[0].events[0].is_downstream);
  EXPECT_EQ(pending[0].events[0].http_response_code, 0);
  EXPECT_THAT(pending[0].events[0].payload_types,
              testing::ElementsAre("Actuation"));
  EXPECT_THAT(pending[0].events[0].message,
              testing::HasSubstr("\"raw\":\"start_payload\""));

  // Server acknowledges seq=1 with HTTP 200, then session registers on stream.
  recorder.OnUpstreamMessage("client_s1",
                             MakeUpstreamMessage("client_s1", /*seq=*/1),
                             /*http_response_code=*/200);
  FakeTransportSession session("client_s1");
  recorder.OnSessionRegistered(&session);
  recorder.OnClientSessionStartGraduated("client_s1");

  // Post-registration seq=2 must be ignored by ClientSessionStartRecorder.
  recorder.OnUpstreamMessage("client_s1",
                             MakeUpstreamMessage("client_s1", /*seq=*/2),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("client_s1",
                             MakeUpstreamMessage("client_s1", /*seq=*/2),
                             /*http_response_code=*/200);

  std::vector<ClientSessionStartSnapshot> graduated =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(graduated.size(), 1u);
  EXPECT_EQ(graduated[0].session_id, "client_s1");
  EXPECT_EQ(graduated[0].status, ClientSessionStartStatus::kGraduated);
  EXPECT_EQ(graduated[0].http_response_code, 200);
  EXPECT_TRUE(graduated[0].completed_wall_time.has_value());
  ASSERT_EQ(graduated[0].events.size(), 1u);
  EXPECT_EQ(graduated[0].events[0].http_response_code, 200);
  EXPECT_EQ(decoding_factory.decode_calls(), 1);
}

TEST(ClientSessionStartRecorderTest,
     ConcurrentRegistrationDoesNotPromotePendingStartOrBackfillResponse) {
  ClientSessionStartRecorder recorder;

  recorder.OnUpstreamMessage("race_s1",
                             MakeUpstreamMessage("race_s1", /*seq=*/1),
                             /*http_response_code=*/0);

  // A concurrent WakeSession()/CreateSession() registers the same session ID
  // while seq=1 is still in flight; this must not graduate the pending start.
  FakeTransportSession session("race_s1");
  recorder.OnSessionRegistered(&session);

  std::vector<ClientSessionStartSnapshot> still_pending =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(still_pending.size(), 1u);
  EXPECT_EQ(still_pending[0].status, ClientSessionStartStatus::kPending);
  EXPECT_EQ(still_pending[0].http_response_code, 0);

  // Responses while registered are ignored (no late backfill).
  recorder.OnUpstreamMessage("race_s1",
                             MakeUpstreamMessage("race_s1", /*seq=*/1),
                             /*http_response_code=*/500);
  recorder.OnClientSessionStartAborted("race_s1");

  std::vector<ClientSessionStartSnapshot> aborted =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(aborted.size(), 1u);
  EXPECT_EQ(aborted[0].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(aborted[0].http_response_code, 0);
}

TEST(ClientSessionStartRecorderTest,
     RecordsAbortedStartsOnHttpErrorAndNetworkError) {
  FakeDecodingHandlerFactory decoding_factory;
  TransportHandlerFactoryRegistryImpl registry;
  registry.RegisterFactory(&decoding_factory);

  ClientSessionStartRecorder recorder(&registry);

  // 1. HTTP 409 conflict before registration.
  recorder.OnUpstreamMessage(
      "conflict_409",
      MakeUpstreamMessage(
          "conflict_409", /*seq=*/1,
          browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_ACTUATION,
          "conflict_payload"),
      /*http_response_code=*/0);
  recorder.OnUpstreamMessage("conflict_409",
                             MakeUpstreamMessage("conflict_409", /*seq=*/1),
                             /*http_response_code=*/409);
  recorder.OnClientSessionStartAborted("conflict_409");

  // 2. Network error (-1) before registration.
  recorder.OnUpstreamMessage(
      "net_err",
      MakeUpstreamMessage(
          "net_err", /*seq=*/1,
          browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_ACTUATION,
          "net_err_payload"),
      /*http_response_code=*/0);
  recorder.OnUpstreamMessage("net_err",
                             MakeUpstreamMessage("net_err", /*seq=*/1),
                             /*http_response_code=*/-1);
  recorder.OnClientSessionStartAborted("net_err");

  // GetAllStarts() returns newest first.
  std::vector<ClientSessionStartSnapshot> starts =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 2u);

  EXPECT_EQ(starts[0].session_id, "net_err");
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[0].http_response_code, -1);
  EXPECT_TRUE(starts[0].completed_wall_time.has_value());
  ASSERT_EQ(starts[0].events.size(), 1u);
  EXPECT_EQ(starts[0].events[0].http_response_code, -1);
  EXPECT_THAT(starts[0].events[0].message,
              testing::HasSubstr("\"raw\":\"net_err_payload\""));

  EXPECT_EQ(starts[1].session_id, "conflict_409");
  EXPECT_EQ(starts[1].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[1].http_response_code, 409);
  EXPECT_TRUE(starts[1].completed_wall_time.has_value());
  ASSERT_EQ(starts[1].events.size(), 1u);
  EXPECT_EQ(starts[1].events[0].http_response_code, 409);
  EXPECT_THAT(starts[1].events[0].message,
              testing::HasSubstr("\"raw\":\"conflict_payload\""));
}

TEST(ClientSessionStartRecorderTest,
     RecordsPost2xxCleanupCloseSessionAndRetryWithSameSessionId) {
  ClientSessionStartRecorder recorder;

  // Attempt 1: seq=1 gets 200, then cancelled -> unregistered seq=2
  // CloseSession is dispatched -> OnClientSessionStartAborted -> seq=2 gets
  // async 200.
  recorder.OnUpstreamMessage("retry_id",
                             MakeUpstreamMessage("retry_id", /*seq=*/1),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("retry_id",
                             MakeUpstreamMessage("retry_id", /*seq=*/1),
                             /*http_response_code=*/200);

  browser_actuator::ControlCommand close_cmd;
  close_cmd.mutable_close_session();
  recorder.OnUpstreamMessage(
      "retry_id",
      MakeUpstreamMessage(
          "retry_id", /*seq=*/2,
          browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
          close_cmd.SerializeAsString()),
      /*http_response_code=*/0);
  recorder.OnClientSessionStartAborted("retry_id");
  recorder.OnUpstreamMessage("retry_id",
                             MakeUpstreamMessage("retry_id", /*seq=*/2),
                             /*http_response_code=*/200);

  // Attempt 2: retry on the same session_id succeeds and graduates.
  recorder.OnUpstreamMessage("retry_id",
                             MakeUpstreamMessage("retry_id", /*seq=*/1),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("retry_id",
                             MakeUpstreamMessage("retry_id", /*seq=*/1),
                             /*http_response_code=*/200);
  FakeTransportSession session("retry_id");
  recorder.OnSessionRegistered(&session);
  recorder.OnClientSessionStartGraduated("retry_id");

  std::vector<ClientSessionStartSnapshot> starts =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 2u);

  // Newest attempt (graduated) is first.
  EXPECT_EQ(starts[0].session_id, "retry_id");
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kGraduated);
  EXPECT_EQ(starts[0].http_response_code, 200);
  ASSERT_EQ(starts[0].events.size(), 1u);
  EXPECT_EQ(starts[0].events[0].http_response_code, 200);

  // Prior aborted attempt preserves both seq=1 and cleanup seq=2 CloseSession.
  EXPECT_EQ(starts[1].session_id, "retry_id");
  EXPECT_EQ(starts[1].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[1].http_response_code, 200);
  ASSERT_EQ(starts[1].events.size(), 2u);
  EXPECT_EQ(starts[1].events[0].http_response_code, 200);
  EXPECT_EQ(starts[1].events[1].http_response_code, 200);
  EXPECT_THAT(starts[1].events[1].payload_types,
              testing::ElementsAre("Control"));
  EXPECT_THAT(starts[1].events[1].message, testing::HasSubstr("close_session"));
}

TEST(ClientSessionStartRecorderTest,
     IgnoresStreamInitiatedSessionsAndStrayUnregisteredMessages) {
  ClientSessionStartRecorder recorder;

  // Stream-initiated session registers first, then sends its first seq=1
  // upstream message and receives downstream messages.
  FakeTransportSession stream_session("stream_s1");
  recorder.OnSessionRegistered(&stream_session);
  recorder.OnUpstreamMessage("stream_s1",
                             MakeUpstreamMessage("stream_s1", /*seq=*/1),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("stream_s1",
                             MakeUpstreamMessage("stream_s1", /*seq=*/1),
                             /*http_response_code=*/200);
  browser_actuator::ActuatorDownstreamMessage downstream;
  downstream.set_session_id("stream_s1");
  recorder.OnDownstreamMessage("stream_s1", downstream,
                               DownstreamDeliveryStatus::kSuccess);

  // Stray unregistered seq=2 for unknown session is ignored.
  recorder.OnUpstreamMessage("unknown_s2",
                             MakeUpstreamMessage("unknown_s2", /*seq=*/2),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("unknown_s2",
                             MakeUpstreamMessage("unknown_s2", /*seq=*/2),
                             /*http_response_code=*/200);
  recorder.OnClientSessionStartAborted("unknown_s2");

  EXPECT_TRUE(recorder.GetAllStarts(/*max_message_bytes=*/4096).empty());

  // If a stream-initiated session later reuses the ID of an earlier aborted
  // client start, its seq=1 must not mutate the aborted record or add a record.
  recorder.OnUpstreamMessage("reused_id",
                             MakeUpstreamMessage("reused_id", /*seq=*/1),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("reused_id",
                             MakeUpstreamMessage("reused_id", /*seq=*/1),
                             /*http_response_code=*/503);
  recorder.OnClientSessionStartAborted("reused_id");

  FakeTransportSession reused_stream("reused_id");
  recorder.OnSessionRegistered(&reused_stream);
  recorder.OnUpstreamMessage("reused_id",
                             MakeUpstreamMessage("reused_id", /*seq=*/1),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("reused_id",
                             MakeUpstreamMessage("reused_id", /*seq=*/1),
                             /*http_response_code=*/200);
  recorder.OnSessionRemoved("reused_id");

  std::vector<ClientSessionStartSnapshot> starts =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 1u);
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[0].http_response_code, 503);

  // After OnSessionRemoved(), a subsequent client-initiated seq=1 for the same
  // session ID is recorded again.
  recorder.OnUpstreamMessage("reused_id",
                             MakeUpstreamMessage("reused_id", /*seq=*/1),
                             /*http_response_code=*/0);
  starts = recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 2u);
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kPending);
  EXPECT_EQ(starts[1].status, ClientSessionStartStatus::kAborted);
}

TEST(ClientSessionStartRecorderTest, EvictsOldestWhenExceedingCapacity) {
  ClientSessionStartRecorder recorder;

  const size_t total = ClientSessionStartRecorder::kMaxRecordedStarts + 3;
  for (size_t i = 0; i < total; ++i) {
    const std::string id = "s_" + base::NumberToString(i);
    recorder.OnUpstreamMessage(id, MakeUpstreamMessage(id, /*seq=*/1),
                               /*http_response_code=*/0);
    recorder.OnUpstreamMessage(id, MakeUpstreamMessage(id, /*seq=*/1),
                               /*http_response_code=*/503);
    recorder.OnClientSessionStartAborted(id);
  }

  std::vector<ClientSessionStartSnapshot> starts =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), ClientSessionStartRecorder::kMaxRecordedStarts);
  // Newest first in GetAllStarts().
  EXPECT_EQ(starts.front().session_id, "s_" + base::NumberToString(total - 1));
  EXPECT_EQ(starts.back().session_id, "s_3");
}

TEST(ClientSessionStartRecorderTest, ScrubsLargeProbePayloads) {
  ClientSessionStartRecorder recorder;

  browser_actuator::TransportProbe large_probe;
  large_probe.mutable_request()->set_payload("PROBE:" + std::string(512, 'x'));
  recorder.OnUpstreamMessage(
      "probe_start",
      MakeUpstreamMessage(
          "probe_start", /*seq=*/1,
          browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_PROBE,
          large_probe.SerializeAsString()),
      /*http_response_code=*/0);

  std::vector<ClientSessionStartSnapshot> starts =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 1u);
  ASSERT_EQ(starts[0].events.size(), 1u);
  EXPECT_THAT(starts[0].events[0].payload_types, testing::ElementsAre("Probe"));
  EXPECT_THAT(starts[0].events[0].message,
              testing::HasSubstr("synthetic bytes elided"));
  EXPECT_THAT(starts[0].events[0].message,
              testing::Not(testing::HasSubstr(std::string(200, 'x'))));
}

TEST(ClientSessionStartRecorderTest, TruncatesOversizedUndecodedMessages) {
  ClientSessionStartRecorder recorder;

  // No handler factory registered, so ACTUATION payload remains undecoded.
  recorder.OnUpstreamMessage(
      "big_start",
      MakeUpstreamMessage(
          "big_start", /*seq=*/1,
          browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_ACTUATION,
          std::string(2048, 'a')),
      /*http_response_code=*/0);

  constexpr size_t kMaxBytes = 128;
  std::vector<ClientSessionStartSnapshot> starts =
      recorder.GetAllStarts(kMaxBytes);
  ASSERT_EQ(starts.size(), 1u);
  ASSERT_EQ(starts[0].events.size(), 1u);
  EXPECT_TRUE(starts[0].events[0].message_truncated);
  EXPECT_LE(starts[0].events[0].message.size(), kMaxBytes);
}

TEST(ClientSessionStartRecorderTest,
     ClearRemovesRecordedStartsAndRegisteredSessionTracking) {
  ClientSessionStartRecorder recorder;

  FakeTransportSession active_stream("stream_active");
  recorder.OnSessionRegistered(&active_stream);

  recorder.OnUpstreamMessage("client_s1",
                             MakeUpstreamMessage("client_s1", /*seq=*/1),
                             /*http_response_code=*/0);
  ASSERT_EQ(recorder.GetAllStarts(/*max_message_bytes=*/4096).size(), 1u);

  recorder.Clear();
  EXPECT_TRUE(recorder.GetAllStarts(/*max_message_bytes=*/4096).empty());

  // Clear() also drops `registered_sessions_` (e.g. on account switch or
  // shutdown) so reusing a prior account's session ID is recorded.
  recorder.OnUpstreamMessage("stream_active",
                             MakeUpstreamMessage("stream_active", /*seq=*/1),
                             /*http_response_code=*/0);
  std::vector<ClientSessionStartSnapshot> starts =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 1u);
  EXPECT_EQ(starts[0].session_id, "stream_active");
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kPending);
}

TEST(ClientSessionStartRecorderTest,
     DoesNotOverwriteOlderAbortedAttemptAfterRetriedSessionGraduates) {
  ClientSessionStartRecorder recorder;

  // Attempt 1 aborts with an in-flight cleanup seq=2 (response code still 0).
  recorder.OnUpstreamMessage("retry_bound",
                             MakeUpstreamMessage("retry_bound", /*seq=*/1),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("retry_bound",
                             MakeUpstreamMessage("retry_bound", /*seq=*/1),
                             /*http_response_code=*/200);
  recorder.OnUpstreamMessage("retry_bound",
                             MakeUpstreamMessage("retry_bound", /*seq=*/2),
                             /*http_response_code=*/0);
  recorder.OnClientSessionStartAborted("retry_bound");

  // Attempt 2 graduates, then closes; a late seq=2 response from attempt 2 must
  // stop at the graduated record and not mutate attempt 1's cleanup event.
  recorder.OnUpstreamMessage("retry_bound",
                             MakeUpstreamMessage("retry_bound", /*seq=*/1),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("retry_bound",
                             MakeUpstreamMessage("retry_bound", /*seq=*/1),
                             /*http_response_code=*/200);
  FakeTransportSession session("retry_bound");
  recorder.OnSessionRegistered(&session);
  recorder.OnClientSessionStartGraduated("retry_bound");
  recorder.OnSessionRemoved("retry_bound");
  recorder.OnUpstreamMessage("retry_bound",
                             MakeUpstreamMessage("retry_bound", /*seq=*/2),
                             /*http_response_code=*/200);

  std::vector<ClientSessionStartSnapshot> starts =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 2u);
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kGraduated);
  EXPECT_EQ(starts[1].status, ClientSessionStartStatus::kAborted);
  ASSERT_EQ(starts[1].events.size(), 2u);
  EXPECT_EQ(starts[1].events[1].http_response_code, 0);
}

TEST(ClientSessionStartRecorderTest,
     AbortsSupersededPendingStartForSameSessionId) {
  ClientSessionStartRecorder recorder;

  recorder.OnUpstreamMessage("dup_pending",
                             MakeUpstreamMessage("dup_pending", /*seq=*/1),
                             /*http_response_code=*/0);
  recorder.OnUpstreamMessage("dup_pending",
                             MakeUpstreamMessage("dup_pending", /*seq=*/1),
                             /*http_response_code=*/0);

  std::vector<ClientSessionStartSnapshot> starts =
      recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 2u);
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kPending);
  EXPECT_EQ(starts[1].status, ClientSessionStartStatus::kAborted);
  EXPECT_TRUE(starts[1].completed_wall_time.has_value());
}

TEST(ClientSessionStartRecorderTest,
     SetHandlerFactoryRegistryNullStopsDecoding) {
  FakeDecodingHandlerFactory decoding_factory;
  TransportHandlerFactoryRegistryImpl registry;
  registry.RegisterFactory(&decoding_factory);

  ClientSessionStartRecorder recorder(&registry);
  recorder.OnUpstreamMessage(
      "before_clear",
      MakeUpstreamMessage(
          "before_clear", /*seq=*/1,
          browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_ACTUATION, "p1"),
      /*http_response_code=*/0);
  EXPECT_EQ(decoding_factory.decode_calls(), 1);

  recorder.SetHandlerFactoryRegistry(nullptr);
  recorder.OnUpstreamMessage(
      "after_clear",
      MakeUpstreamMessage(
          "after_clear", /*seq=*/1,
          browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_ACTUATION, "p2"),
      /*http_response_code=*/0);
  EXPECT_EQ(decoding_factory.decode_calls(), 1);
}

TEST(ClientSessionStartRecorderTest,
     SessionStreamRecorderFactoryRemainsIndependent) {
  SessionStreamRecorderFactory stream_factory;
  ClientSessionStartRecorder start_recorder;

  // 1. Client-initiated start succeeds and graduates, then sends seq=2.
  browser_actuator::ActuatorUpstreamMessage seq1 =
      MakeUpstreamMessage("graduated_s1", /*seq=*/1);
  stream_factory.OnUpstreamMessage("graduated_s1", seq1, 0);
  start_recorder.OnUpstreamMessage("graduated_s1", seq1, 0);
  stream_factory.OnUpstreamMessage("graduated_s1", seq1, 200);
  start_recorder.OnUpstreamMessage("graduated_s1", seq1, 200);

  FakeTransportSession session("graduated_s1");
  stream_factory.OnSessionRegistered(&session);
  start_recorder.OnSessionRegistered(&session);
  start_recorder.OnClientSessionStartGraduated("graduated_s1");

  browser_actuator::ActuatorUpstreamMessage seq2 =
      MakeUpstreamMessage("graduated_s1", /*seq=*/2);
  stream_factory.OnUpstreamMessage("graduated_s1", seq2, 0);
  start_recorder.OnUpstreamMessage("graduated_s1", seq2, 0);
  stream_factory.OnUpstreamMessage("graduated_s1", seq2, 200);
  start_recorder.OnUpstreamMessage("graduated_s1", seq2, 200);

  // 2. Failed client-initiated start aborts before registration.
  browser_actuator::ActuatorUpstreamMessage failed =
      MakeUpstreamMessage("failed_s2", /*seq=*/1);
  stream_factory.OnUpstreamMessage("failed_s2", failed, 0);
  start_recorder.OnUpstreamMessage("failed_s2", failed, 0);
  stream_factory.OnUpstreamMessage("failed_s2", failed, 503);
  start_recorder.OnUpstreamMessage("failed_s2", failed, 503);
  stream_factory.OnClientSessionStartAborted("failed_s2");
  start_recorder.OnClientSessionStartAborted("failed_s2");

  // SessionStreamRecorderFactory only records stream-registered sessions and
  // post-registration messages (seq=2), untouched by pre-graduation seq=1 or
  // aborted starts.
  std::vector<SessionSnapshot> stream_sessions = stream_factory.GetAllSessions(
      /*max_events=*/10, /*max_message_bytes=*/4096);
  ASSERT_EQ(stream_sessions.size(), 1u);
  EXPECT_EQ(stream_sessions[0].session_id, "graduated_s1");
  ASSERT_EQ(stream_sessions[0].events.size(), 1u);
  EXPECT_THAT(stream_sessions[0].events[0].message,
              testing::HasSubstr("\"client_sequence_number\":\"2\""));

  // ClientSessionStartRecorder records both pre-graduation attempts cleanly.
  std::vector<ClientSessionStartSnapshot> starts =
      start_recorder.GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 2u);
  EXPECT_EQ(starts[0].session_id, "failed_s2");
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[0].http_response_code, 503);
  EXPECT_EQ(starts[1].session_id, "graduated_s1");
  EXPECT_EQ(starts[1].status, ClientSessionStartStatus::kGraduated);
  EXPECT_EQ(starts[1].http_response_code, 200);
}

}  // namespace
}  // namespace stream_transport
