// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/sharing_message/proto/actuator_downstream_message.pb.h"
#include "components/sharing_message/proto/glic_experimental_triggering.pb.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/stream_transport/internal/features.h"
#include "components/stream_transport/internal/probe_payload.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "components/stream_transport/internal/test_support/fake_proto_stream_server.h"
#include "components/stream_transport/internal/transport_channel_impl.h"
#include "components/stream_transport/internal/transport_service_impl.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/payload_type_mapping.h"
#include "components/stream_transport/public/transport_channel.h"
#include "components/stream_transport/public/transport_handler.h"
#include "components/stream_transport/public/transport_handler_factory.h"
#include "components/stream_transport/public/transport_handler_factory_registry.h"
#include "components/stream_transport/public/transport_session.h"
#include "components/stream_transport/test_support/proto_stream/wait_for.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace stream_transport {
namespace {

// Test-only endpoints, so that the test does not depend on the
// endpoints any embedder configures.
constexpr char kTestWatchSessionsEndpoint[] =
    "https://transport.test/v1:watchSessions";
constexpr char kTestSendSessionMessageEndpoint[] =
    "https://transport.test/v1:sendSessionMessage";

browser_actuator::ActuatorDownstreamMessage BuildDownstreamControlMessage(
    std::string_view session_id,
    int64_t sequence_number,
    const browser_actuator::ControlCommand& command) {
  browser_actuator::ActuatorDownstreamMessage msg;
  msg.set_session_id(std::string(session_id));
  msg.set_sequence_number(sequence_number);
  auto* typed = msg.add_typed_payloads();
  typed->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  typed->mutable_proto_payload()->set_type_url(
      std::string(ExpectedTypeUrl(PayloadType::kControl)));
  typed->mutable_proto_payload()->set_value(command.SerializeAsString());
  return msg;
}

browser_actuator::ActuatorDownstreamMessage BuildDownstreamProbeMessage(
    std::string_view session_id,
    int64_t sequence_number,
    const browser_actuator::TransportProbe& probe) {
  browser_actuator::ActuatorDownstreamMessage msg;
  msg.set_session_id(std::string(session_id));
  msg.set_sequence_number(sequence_number);
  auto* typed = msg.add_typed_payloads();
  typed->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_PROBE);
  typed->mutable_proto_payload()->set_type_url(
      std::string(ExpectedTypeUrl(PayloadType::kProbe)));
  typed->mutable_proto_payload()->set_value(probe.SerializeAsString());
  return msg;
}

browser_actuator::ActuatorDownstreamMessage
BuildDownstreamExperimentalTriggeringMessage(
    std::string_view session_id,
    int64_t sequence_number,
    const components_sharing_message::GlicExperimentalTriggering& payload) {
  browser_actuator::ActuatorDownstreamMessage msg;
  msg.set_session_id(std::string(session_id));
  msg.set_sequence_number(sequence_number);
  auto* typed = msg.add_typed_payloads();
  typed->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  typed->mutable_proto_payload()->set_type_url(
      std::string(ExpectedTypeUrl(PayloadType::kExperimentalTriggering)));
  typed->mutable_proto_payload()->set_value(payload.SerializeAsString());
  return msg;
}

// A real feature handler that records incoming `kExperimentalTriggering`
// payloads and optionally sends an upstream reply on `session_`.
class EchoExperimentalTriggeringHandler : public TransportHandler {
 public:
  EchoExperimentalTriggeringHandler(
      TransportSession* session,
      std::vector<components_sharing_message::GlicExperimentalTriggering>*
          received_messages,
      bool send_upstream_reply)
      : session_(session),
        received_messages_(received_messages),
        send_upstream_reply_(send_upstream_reply) {}

  void OnMessage(PayloadType payload_type,
                 std::string_view serialized_payload) override {
    EXPECT_EQ(payload_type, PayloadType::kExperimentalTriggering);
    components_sharing_message::GlicExperimentalTriggering parsed;
    ASSERT_TRUE(parsed.ParseFromArray(serialized_payload.data(),
                                      serialized_payload.size()));
    received_messages_->push_back(parsed);

    if (send_upstream_reply_) {
      components_sharing_message::GlicExperimentalTriggering reply;
      reply.set_context_id("ack:" + parsed.context_id());
      EXPECT_TRUE(
          session_
              ->SendUpstreamMessage(PayloadType::kExperimentalTriggering, reply)
              .has_value());
    }
  }

 private:
  const raw_ptr<TransportSession> session_;
  const raw_ptr<
      std::vector<components_sharing_message::GlicExperimentalTriggering>>
      received_messages_;
  const bool send_upstream_reply_;
};

// TODO(crbug.com/566363773): Add an integration test for the concrete
// BrowserActuator action payload handler once the wire payload type is
// defined in ActuatorDownstreamPayloadType.
class EchoExperimentalTriggeringFactory : public TransportHandlerFactory {
 public:
  explicit EchoExperimentalTriggeringFactory(
      std::vector<components_sharing_message::GlicExperimentalTriggering>*
          received_messages,
      bool send_upstream_reply = true)
      : received_messages_(received_messages),
        send_upstream_reply_(send_upstream_reply) {}

  FactoryId GetFactoryId() const override {
    return FactoryId::kExperimentalTriggering;
  }

  std::vector<PayloadType> GetSupportedPayloadTypes() const override {
    return {PayloadType::kExperimentalTriggering};
  }

  std::unique_ptr<TransportHandler> OnNewSession(
      TransportSession* session) override {
    return std::make_unique<EchoExperimentalTriggeringHandler>(
        session, received_messages_, send_upstream_reply_);
  }

  std::optional<base::DictValue> DecodePayloadForDiagnostics(
      PayloadType payload_type,
      MessageDirection direction,
      std::string_view type_url,
      std::string_view serialized_payload) const override {
    if (payload_type != PayloadType::kExperimentalTriggering) {
      return std::nullopt;
    }
    components_sharing_message::GlicExperimentalTriggering parsed;
    if (!parsed.ParseFromString(serialized_payload)) {
      return std::nullopt;
    }
    base::DictValue dict;
    dict.Set("direction", direction == MessageDirection::kDownstream
                              ? "downstream"
                              : "upstream");
    dict.Set("context_id", parsed.context_id());
    return dict;
  }

 private:
  const raw_ptr<
      std::vector<components_sharing_message::GlicExperimentalTriggering>>
      received_messages_;
  const bool send_upstream_reply_;
};

// Component-level integration tests exercising the full
// `TransportServiceImpl` stack (`ProtoStreamClient`, `RustStreamFramer`,
// `UpstreamMessageClient`, `OAuthTokenGetterImpl`, `TransportChannelImpl`,
// `TransportSessionRegistryImpl`, `TransportSessionImpl`, and
// `ControlTransportHandler`) against `FakeProtoStreamServer` and
// `TestURLLoaderFactory`.
class TransportServiceIntegrationTest : public testing::Test {
 protected:
  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{kBrowserActuatorChannelEnabled},
        /*disabled_features=*/{});

    identity_test_env_.MakePrimaryAccountAvailable(
        "user@example.com", signin::ConsentLevel::kSignin);
    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);

    TransportServiceConfig config;
    config.watch_sessions_endpoint = GURL(kTestWatchSessionsEndpoint);
    config.send_session_message_endpoint =
        GURL(kTestSendSessionMessageEndpoint);
    config.record_sessions = true;
    service_ = std::make_unique<TransportServiceImpl>(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        identity_test_env_.identity_manager(), std::move(config));
  }

  // Waits for an upstream HTTP POST request, parses its protobuf body into
  // `SendSessionMessageRequest`, and completes the request with HTTP 200 OK.
  browser_actuator::SendSessionMessageRequest WaitForUpstreamRequest() {
    const GURL upstream_url = GURL(kTestSendSessionMessageEndpoint);
    browser_actuator::SendSessionMessageRequest parsed;
    bool received = WaitFor([&]() {
      auto* pending_requests = test_url_loader_factory_.pending_requests();
      for (auto it = pending_requests->begin(); it != pending_requests->end();
           ++it) {
        if (it->request.url == upstream_url) {
          EXPECT_TRUE(
              parsed.ParseFromString(network::GetUploadData(it->request)));

          browser_actuator::SendSessionMessageResponse response;
          test_url_loader_factory_.SimulateResponseForPendingRequest(
              upstream_url.spec(), response.SerializeAsString(), net::HTTP_OK,
              network::TestURLLoaderFactory::kUrlMatchPrefix);
          return true;
        }
      }
      return false;
    });
    EXPECT_TRUE(received) << "Timed out waiting for upstream POST to "
                          << upstream_url;
    return parsed;
  }

  void TearDown() override {
    service_.reset();
    received_messages_.clear();
  }

  TransportChannelImpl* channel_impl() {
    return static_cast<TransportChannelImpl*>(service_->GetChannel());
  }

  std::vector<components_sharing_message::GlicExperimentalTriggering>
      received_messages_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList scoped_feature_list_;
  signin::IdentityTestEnvironment identity_test_env_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TransportServiceImpl> service_;
};

TEST_F(TransportServiceIntegrationTest,
       DownstreamStartSessionTriggersUpstreamStartSessionAck) {
  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  TransportSession* session = service_->CreateSession(
      "session-handshake-1", InitIngressSource::kUnspecified);
  ASSERT_NE(session, nullptr);

  stream_server.WaitForConnection();
  ASSERT_EQ(stream_server.last_watch_request().sessions_size(), 1);
  EXPECT_EQ(stream_server.last_watch_request().sessions(0).session_id(),
            "session-handshake-1");
  EXPECT_EQ(stream_server.last_watch_request()
                .sessions(0)
                .last_seen_sequence_number(),
            0);

  // Push a downstream StartSession ControlCommand on the stream.
  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  stream_server.PushMessage(BuildDownstreamControlMessage(
      "session-handshake-1", /*sequence_number=*/1, start_cmd));

  // ControlTransportHandler must unpack StartSession and reply with an upstream
  // StartSessionAck via UpstreamMessageClient.
  browser_actuator::SendSessionMessageRequest upstream_req =
      WaitForUpstreamRequest();
  const browser_actuator::ActuatorUpstreamMessage& upstream_msg =
      upstream_req.actuator_upstream_message();
  EXPECT_EQ(upstream_msg.session_id(), "session-handshake-1");
  EXPECT_EQ(upstream_msg.client_sequence_number(), 1);
  EXPECT_EQ(upstream_msg.responding_to_sequence_number(), 1);
  ASSERT_EQ(upstream_msg.typed_payloads_size(), 1);
  EXPECT_EQ(upstream_msg.typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  EXPECT_EQ(upstream_msg.typed_payloads(0).proto_payload().type_url(),
            ExpectedTypeUrl(PayloadType::kControl));

  browser_actuator::ControlCommand ack_cmd;
  ASSERT_TRUE(ack_cmd.ParseFromString(
      upstream_msg.typed_payloads(0).proto_payload().value()));
  EXPECT_TRUE(ack_cmd.has_start_session_ack());

  // Verify chrome://browser-actuator-internals SessionStreamRecorderFactory
  // records the downstream `StartSession` envelope before the upstream
  // `StartSessionAck` it triggered.
  SessionStreamRecorderFactory* recorder_factory =
      service_->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);
  base::DictValue dump = recorder_factory->ExportAllSessionsAsValue();
  const base::ListValue* sessions = dump.FindList("sessions");
  ASSERT_NE(sessions, nullptr);
  ASSERT_EQ(sessions->size(), 1u);
  const base::DictValue* session_dict = (*sessions)[0].GetIfDict();
  ASSERT_NE(session_dict, nullptr);
  EXPECT_EQ(*session_dict->FindString("session_id"), "session-handshake-1");
  EXPECT_EQ(session_dict->FindBool("is_active"), true);
  EXPECT_EQ(session_dict->FindInt("total_downstream_messages"), 1);
  EXPECT_EQ(session_dict->FindInt("total_upstream_messages"), 1);
  const base::ListValue* events = session_dict->FindList("events");
  ASSERT_NE(events, nullptr);
  ASSERT_EQ(events->size(), 2u);
  const base::DictValue* first_event = (*events)[0].GetIfDict();
  ASSERT_NE(first_event, nullptr);
  EXPECT_THAT(first_event->FindString("direction"),
              testing::Pointee(testing::Eq("Downstream")));
  EXPECT_THAT(first_event->FindStringByDottedPath("message.sequence_number"),
              testing::Pointee(testing::Eq("1")));
  const base::DictValue* second_event = (*events)[1].GetIfDict();
  ASSERT_NE(second_event, nullptr);
  EXPECT_THAT(second_event->FindString("direction"),
              testing::Pointee(testing::Eq("Upstream")));
}

TEST_F(
    TransportServiceIntegrationTest,
    DownstreamExperimentalTriggeringReachesFeatureHandlerAndCorrelatesUpstreamReply) {
  EchoExperimentalTriggeringFactory feature_factory(
      &received_messages_,
      /*send_upstream_reply=*/true);
  service_->GetChannel()->GetHandlerFactoryRegistry()->RegisterFactory(
      &feature_factory);
  base::ScopedClosureRunner unregister_runner(base::BindOnce(
      &TransportHandlerFactoryRegistry::UnregisterFactory,
      base::Unretained(service_->GetChannel()->GetHandlerFactoryRegistry()),
      &feature_factory));

  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  TransportSession* session = service_->CreateSession(
      "session-feature-1", InitIngressSource::kUnspecified);
  ASSERT_NE(session, nullptr);
  stream_server.WaitForConnection();

  components_sharing_message::GlicExperimentalTriggering downstream_payload;
  downstream_payload.set_context_id("navigate:https://example.com");
  stream_server.PushMessage(BuildDownstreamExperimentalTriggeringMessage(
      "session-feature-1", /*sequence_number=*/1, downstream_payload));

  browser_actuator::SendSessionMessageRequest upstream_req =
      WaitForUpstreamRequest();
  ASSERT_EQ(received_messages_.size(), 1u);
  EXPECT_EQ(received_messages_[0].context_id(), "navigate:https://example.com");

  const browser_actuator::ActuatorUpstreamMessage& upstream_msg =
      upstream_req.actuator_upstream_message();
  EXPECT_EQ(upstream_msg.session_id(), "session-feature-1");
  EXPECT_EQ(upstream_msg.client_sequence_number(), 1);
  EXPECT_FALSE(upstream_msg.has_responding_to_sequence_number());
  ASSERT_EQ(upstream_msg.typed_payloads_size(), 1);
  EXPECT_EQ(
      upstream_msg.typed_payloads(0).payload_type(),
      browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  EXPECT_EQ(upstream_msg.typed_payloads(0).proto_payload().type_url(),
            ExpectedTypeUrl(PayloadType::kExperimentalTriggering));

  components_sharing_message::GlicExperimentalTriggering upstream_reply;
  ASSERT_TRUE(upstream_reply.ParseFromString(
      upstream_msg.typed_payloads(0).proto_payload().value()));
  EXPECT_EQ(upstream_reply.context_id(), "ack:navigate:https://example.com");

  // Verify `TransportServiceImpl` wired the handler factory registry into
  // `SessionStreamRecorderFactory` so feature payloads decode for both
  // directions.
  SessionStreamRecorderFactory* recorder_factory =
      service_->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);
  base::DictValue dump = recorder_factory->ExportAllSessionsAsValue();
  const base::ListValue* sessions = dump.FindList("sessions");
  ASSERT_NE(sessions, nullptr);
  ASSERT_EQ(sessions->size(), 1u);
  const base::DictValue* session_dict = (*sessions)[0].GetIfDict();
  ASSERT_NE(session_dict, nullptr);
  const base::ListValue* events = session_dict->FindList("events");
  ASSERT_NE(events, nullptr);
  ASSERT_EQ(events->size(), 2u);

  auto find_decoded_value = [events](size_t index) -> const base::DictValue* {
    const base::DictValue* event = (*events)[index].GetIfDict();
    const base::ListValue* payloads =
        event ? event->FindListByDottedPath("message.typed_payloads") : nullptr;
    if (!payloads || payloads->size() != 1u) {
      return nullptr;
    }
    const base::DictValue* payload = (*payloads)[0].GetIfDict();
    return payload ? payload->FindDictByDottedPath("proto_payload.value")
                   : nullptr;
  };

  const base::DictValue* down_value = find_decoded_value(0);
  ASSERT_NE(down_value, nullptr);
  EXPECT_THAT(down_value->FindString("direction"),
              testing::Pointee(testing::Eq("downstream")));
  EXPECT_THAT(down_value->FindString("context_id"),
              testing::Pointee(testing::Eq("navigate:https://example.com")));

  const base::DictValue* up_value = find_decoded_value(1);
  ASSERT_NE(up_value, nullptr);
  EXPECT_THAT(up_value->FindString("direction"),
              testing::Pointee(testing::Eq("upstream")));
  EXPECT_THAT(
      up_value->FindString("context_id"),
      testing::Pointee(testing::Eq("ack:navigate:https://example.com")));
}

TEST_F(TransportServiceIntegrationTest, DownstreamCloseSessionDestroysSession) {
  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  ASSERT_NE(service_->CreateSession("session-to-close",
                                    InitIngressSource::kUnspecified),
            nullptr);
  stream_server.WaitForConnection();

  browser_actuator::ControlCommand close_cmd;
  close_cmd.mutable_close_session();
  stream_server.PushMessage(BuildDownstreamControlMessage(
      "session-to-close", /*sequence_number=*/2, close_cmd));

  ASSERT_TRUE(WaitFor(
      [&]() { return service_->GetSession("session-to-close") == nullptr; }));

  SessionStreamRecorderFactory* recorder_factory =
      service_->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);
  base::DictValue dump = recorder_factory->ExportAllSessionsAsValue();
  const base::ListValue* sessions = dump.FindList("sessions");
  ASSERT_NE(sessions, nullptr);
  ASSERT_EQ(sessions->size(), 1u);
  const base::DictValue* session_dict = (*sessions)[0].GetIfDict();
  ASSERT_NE(session_dict, nullptr);
  EXPECT_EQ(*session_dict->FindString("session_id"), "session-to-close");
  EXPECT_EQ(session_dict->FindBool("is_active"), false);
  EXPECT_EQ(session_dict->FindInt("total_downstream_messages"), 1);
  const base::ListValue* events = session_dict->FindList("events");
  ASSERT_NE(events, nullptr);
  ASSERT_EQ(events->size(), 1u);
  const base::DictValue* e0 = (*events)[0].GetIfDict();
  ASSERT_NE(e0, nullptr);
  EXPECT_EQ(*e0->FindString("direction"), "Downstream");
}

TEST_F(TransportServiceIntegrationTest,
       ClientCloseSessionRecordsUpstreamCloseSessionInHistory) {
  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  TransportSession* session = service_->CreateSession(
      "session-client-close", InitIngressSource::kUnspecified);
  ASSERT_NE(session, nullptr);
  stream_server.WaitForConnection();

  session->Close();

  EXPECT_EQ(service_->GetSession("session-client-close"), nullptr);

  // The wire request carries a single `CloseSession` control command.
  browser_actuator::SendSessionMessageRequest upstream_req =
      WaitForUpstreamRequest();
  const browser_actuator::ActuatorUpstreamMessage& upstream_msg =
      upstream_req.actuator_upstream_message();
  EXPECT_EQ(upstream_msg.session_id(), "session-client-close");
  ASSERT_EQ(upstream_msg.typed_payloads_size(), 1);
  EXPECT_EQ(upstream_msg.typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  const std::string& sent_payload =
      upstream_msg.typed_payloads(0).proto_payload().value();
  browser_actuator::ControlCommand sent_cmd;
  ASSERT_TRUE(sent_cmd.ParseFromString(sent_payload));
  EXPECT_TRUE(sent_cmd.has_close_session());

  SessionStreamRecorderFactory* recorder_factory =
      service_->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);
  base::DictValue dump = recorder_factory->ExportAllSessionsAsValue();
  const base::ListValue* sessions = dump.FindList("sessions");
  ASSERT_NE(sessions, nullptr);
  ASSERT_EQ(sessions->size(), 1u);
  const base::DictValue* session_dict = (*sessions)[0].GetIfDict();
  ASSERT_NE(session_dict, nullptr);
  EXPECT_EQ(*session_dict->FindString("session_id"), "session-client-close");
  EXPECT_EQ(session_dict->FindBool("is_active"), false);
  EXPECT_EQ(session_dict->FindInt("total_upstream_messages"), 1);
  const base::ListValue* events = session_dict->FindList("events");
  ASSERT_NE(events, nullptr);
  ASSERT_EQ(events->size(), 1u);
  const base::DictValue* e0 = (*events)[0].GetIfDict();
  ASSERT_NE(e0, nullptr);
  EXPECT_EQ(*e0->FindString("direction"), "Upstream");

  // The recorded event carries the decoded `CloseSession` command.
  const base::ListValue* recorded_payloads =
      e0->FindListByDottedPath("message.typed_payloads");
  ASSERT_NE(recorded_payloads, nullptr);
  ASSERT_EQ(recorded_payloads->size(), 1u);
  const base::DictValue* recorded_payload = (*recorded_payloads)[0].GetIfDict();
  ASSERT_NE(recorded_payload, nullptr);
  const base::DictValue* recorded_proto_payload =
      recorded_payload->FindDict("proto_payload");
  ASSERT_NE(recorded_proto_payload, nullptr);
  EXPECT_EQ(*recorded_proto_payload->FindString("type_url"),
            ExpectedTypeUrl(PayloadType::kControl));
  const base::DictValue* recorded_value =
      recorded_proto_payload->FindDict("value");
  ASSERT_NE(recorded_value, nullptr);
  EXPECT_NE(recorded_value->FindDict("close_session"), nullptr);
}

TEST_F(TransportServiceIntegrationTest,
       DownstreamCloseChannelDisconnectsStream) {
  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  ASSERT_NE(service_->CreateSession("session-channel-close",
                                    InitIngressSource::kUnspecified),
            nullptr);
  stream_server.WaitForConnection();
  ASSERT_TRUE(WaitFor([&]() {
    return channel_impl()->downstream_connection_state() ==
           DownstreamConnectionState::kConnected;
  }));

  browser_actuator::ControlCommand close_channel_cmd;
  close_channel_cmd.mutable_close_channel();
  stream_server.PushMessage(BuildDownstreamControlMessage(
      "session-channel-close", /*sequence_number=*/3, close_channel_cmd));

  ASSERT_TRUE(WaitFor([&]() {
    return channel_impl()->downstream_connection_state() ==
           DownstreamConnectionState::kDisconnected;
  }));

  SessionStreamRecorderFactory* recorder_factory =
      service_->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);
  base::DictValue dump = recorder_factory->ExportAllSessionsAsValue();
  const base::ListValue* sessions = dump.FindList("sessions");
  ASSERT_NE(sessions, nullptr);
  ASSERT_EQ(sessions->size(), 1u);
  const base::DictValue* session_dict = (*sessions)[0].GetIfDict();
  ASSERT_NE(session_dict, nullptr);
  EXPECT_EQ(session_dict->FindInt("total_downstream_messages"), 1);
  const base::ListValue* events = session_dict->FindList("events");
  ASSERT_NE(events, nullptr);
  ASSERT_EQ(events->size(), 1u);
  const base::DictValue* e0 = (*events)[0].GetIfDict();
  ASSERT_NE(e0, nullptr);
  EXPECT_EQ(*e0->FindString("direction"), "Downstream");
}

TEST_F(TransportServiceIntegrationTest,
       KeepAliveNoopIgnoredAndReconnectResumesFromLastSeenSequenceNumber) {
  EchoExperimentalTriggeringFactory feature_factory(
      &received_messages_, /*send_upstream_reply=*/false);
  service_->GetChannel()->GetHandlerFactoryRegistry()->RegisterFactory(
      &feature_factory);
  base::ScopedClosureRunner unregister_runner(base::BindOnce(
      &TransportHandlerFactoryRegistry::UnregisterFactory,
      base::Unretained(service_->GetChannel()->GetHandlerFactoryRegistry()),
      &feature_factory));

  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  ASSERT_NE(service_->CreateSession("session-resume",
                                    InitIngressSource::kUnspecified),
            nullptr);
  stream_server.WaitForConnection();
  EXPECT_EQ(stream_server.connection_count(), 1);
  EXPECT_EQ(stream_server.last_watch_request()
                .sessions(0)
                .last_seen_sequence_number(),
            0);

  // 1. Push a StreamBody noop keep-alive followed by sequence_number = 1.
  stream_server.PushKeepAlive("keepalive-1");
  components_sharing_message::GlicExperimentalTriggering payload_1;
  payload_1.set_context_id("step-1");
  stream_server.PushMessage(BuildDownstreamExperimentalTriggeringMessage(
      "session-resume", /*sequence_number=*/1, payload_1));
  ASSERT_TRUE(WaitFor([&]() { return received_messages_.size() == 1u; }));
  EXPECT_EQ(received_messages_[0].context_id(), "step-1");

  // 2. Abort the stream with a network reset and advance mock time by the 3s
  // base reconnection delay so ProtoStreamClient reconnects with the updated
  // resume position.
  stream_server.AbortWithNetworkError(net::ERR_CONNECTION_RESET);
  task_environment_.FastForwardBy(base::Seconds(3));
  stream_server.WaitForConnection();

  EXPECT_EQ(stream_server.connection_count(), 2);
  ASSERT_EQ(stream_server.last_watch_request().sessions_size(), 1);
  EXPECT_EQ(stream_server.last_watch_request().sessions(0).session_id(),
            "session-resume");
  EXPECT_EQ(stream_server.last_watch_request()
                .sessions(0)
                .last_seen_sequence_number(),
            1);
}

TEST_F(TransportServiceIntegrationTest,
       StreamStatusTrailersCleanlyFinishWithoutReconnecting) {
  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  ASSERT_NE(service_->CreateSession("session-status-finish",
                                    InitIngressSource::kUnspecified),
            nullptr);
  stream_server.WaitForConnection();
  ASSERT_TRUE(WaitFor([&]() {
    return channel_impl()->downstream_connection_state() ==
           DownstreamConnectionState::kConnected;
  }));

  stream_server.PushTrailersAndFinish(/*rpc_status_code=*/0, "OK");
  ASSERT_TRUE(WaitFor([&]() {
    return channel_impl()->downstream_connection_state() ==
           DownstreamConnectionState::kDisconnected;
  }));
  task_environment_.FastForwardBy(base::Seconds(10));

  EXPECT_EQ(channel_impl()->downstream_connection_state(),
            DownstreamConnectionState::kDisconnected);
  EXPECT_EQ(stream_server.connection_count(), 1);
}

TEST_F(
    TransportServiceIntegrationTest,
    DownstreamUnknownPayloadTypeDroppedGracefullyAndSubsequentPayloadDelivered) {
  EchoExperimentalTriggeringFactory feature_factory(
      &received_messages_, /*send_upstream_reply=*/false);
  service_->GetChannel()->GetHandlerFactoryRegistry()->RegisterFactory(
      &feature_factory);
  base::ScopedClosureRunner unregister_runner(base::BindOnce(
      &TransportHandlerFactoryRegistry::UnregisterFactory,
      base::Unretained(service_->GetChannel()->GetHandlerFactoryRegistry()),
      &feature_factory));

  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  ASSERT_NE(service_->CreateSession("session-unknown-type",
                                    InitIngressSource::kUnspecified),
            nullptr);
  stream_server.WaitForConnection();

  // 1. Push a downstream message carrying an unknown / future payload type
  // (such as a future BrowserActuator wire payload before proto enum
  // assignment).
  browser_actuator::ActuatorDownstreamMessage unknown_msg;
  unknown_msg.set_session_id("session-unknown-type");
  unknown_msg.set_sequence_number(1);
  auto* typed = unknown_msg.add_typed_payloads();
  typed->set_payload_type(
      static_cast<browser_actuator::ActuatorDownstreamPayloadType>(999));
  typed->mutable_proto_payload()->set_type_url(
      "type.googleapis.com/testing.UnknownFuturePayload");
  typed->mutable_proto_payload()->set_value("raw_payload");
  stream_server.PushMessage(unknown_msg);

  // 2. Push a subsequent valid experimental triggering message.
  components_sharing_message::GlicExperimentalTriggering downstream_payload;
  downstream_payload.set_context_id("step-after-unknown");
  stream_server.PushMessage(BuildDownstreamExperimentalTriggeringMessage(
      "session-unknown-type", /*sequence_number=*/2, downstream_payload));

  ASSERT_TRUE(WaitFor([&]() { return received_messages_.size() == 1u; }));
  EXPECT_EQ(received_messages_[0].context_id(), "step-after-unknown");
  EXPECT_NE(service_->GetSession("session-unknown-type"), nullptr);
}

TEST_F(TransportServiceIntegrationTest,
       OutOfOrderDownstreamMessagesDeliveredInSequence) {
  EchoExperimentalTriggeringFactory feature_factory(
      &received_messages_, /*send_upstream_reply=*/true);
  service_->GetChannel()->GetHandlerFactoryRegistry()->RegisterFactory(
      &feature_factory);
  base::ScopedClosureRunner unregister_runner(base::BindOnce(
      &TransportHandlerFactoryRegistry::UnregisterFactory,
      base::Unretained(service_->GetChannel()->GetHandlerFactoryRegistry()),
      &feature_factory));

  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  ASSERT_NE(service_->CreateSession("session-reordered",
                                    InitIngressSource::kUnspecified),
            nullptr);
  stream_server.WaitForConnection();

  components_sharing_message::GlicExperimentalTriggering payload_2;
  payload_2.set_context_id("step-2");
  stream_server.PushMessage(BuildDownstreamExperimentalTriggeringMessage(
      "session-reordered", /*sequence_number=*/2, payload_2));

  components_sharing_message::GlicExperimentalTriggering payload_1;
  payload_1.set_context_id("step-1");
  stream_server.PushMessage(BuildDownstreamExperimentalTriggeringMessage(
      "session-reordered", /*sequence_number=*/1, payload_1));

  browser_actuator::SendSessionMessageRequest req_1 = WaitForUpstreamRequest();
  browser_actuator::SendSessionMessageRequest req_2 = WaitForUpstreamRequest();

  ASSERT_EQ(received_messages_.size(), 2u);
  EXPECT_EQ(received_messages_[0].context_id(), "step-1");
  EXPECT_EQ(received_messages_[1].context_id(), "step-2");
  EXPECT_EQ(req_1.actuator_upstream_message().client_sequence_number(), 1);
  EXPECT_FALSE(
      req_1.actuator_upstream_message().has_responding_to_sequence_number());
  EXPECT_EQ(req_2.actuator_upstream_message().client_sequence_number(), 2);
  EXPECT_FALSE(
      req_2.actuator_upstream_message().has_responding_to_sequence_number());
}

TEST_F(
    TransportServiceIntegrationTest,
    DownstreamProbeRequestStreamsLargePayloadAndEmitsImmediateAndDelayedFanOut) {
  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  TransportSession* session = service_->CreateSession(
      "session-probe-e2e", InitIngressSource::kUnspecified);
  ASSERT_NE(session, nullptr);
  stream_server.WaitForConnection();

  // Establish sequence 1 (`StartSession`) so the probe runs at sequence 2 and
  // exercises non-1 `responding_to_sequence_number` correlation.
  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  stream_server.PushMessage(BuildDownstreamControlMessage(
      "session-probe-e2e", /*sequence_number=*/1, start_cmd));
  browser_actuator::SendSessionMessageRequest start_ack =
      WaitForUpstreamRequest();
  EXPECT_EQ(start_ack.actuator_upstream_message().client_sequence_number(), 1);
  EXPECT_EQ(
      start_ack.actuator_upstream_message().responding_to_sequence_number(), 1);

  const ProbeResponseSpecInput specs[] = {
      {.payload_size_bytes = 128, .delay_ms = 0},
      {.payload_size_bytes = 4096, .delay_ms = 150},
  };
  base::expected<browser_actuator::TransportProbe::ProbeRequest, std::string>
      probe_request = BuildProbeRequest(
          "e2e-probe-1", /*request_payload_size_bytes=*/20'000, specs);
  ASSERT_TRUE(probe_request.has_value());

  browser_actuator::TransportProbe probe;
  *probe.mutable_request() = *probe_request;
  stream_server.PushMessage(BuildDownstreamProbeMessage(
      "session-probe-e2e", /*sequence_number=*/2, probe));

  // First response (`delay_ms = 0`) is sent immediately with
  // `responding_to_sequence_number = 2`.
  browser_actuator::SendSessionMessageRequest req_0 = WaitForUpstreamRequest();
  const browser_actuator::ActuatorUpstreamMessage& msg_0 =
      req_0.actuator_upstream_message();
  EXPECT_EQ(msg_0.session_id(), "session-probe-e2e");
  EXPECT_EQ(msg_0.client_sequence_number(), 2);
  ASSERT_TRUE(msg_0.has_responding_to_sequence_number());
  EXPECT_EQ(msg_0.responding_to_sequence_number(), 2);
  ASSERT_EQ(msg_0.typed_payloads_size(), 1);
  EXPECT_EQ(msg_0.typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_PROBE);
  EXPECT_EQ(msg_0.typed_payloads(0).proto_payload().type_url(),
            ExpectedTypeUrl(PayloadType::kProbe));

  browser_actuator::TransportProbe reply_0;
  ASSERT_TRUE(
      reply_0.ParseFromString(msg_0.typed_payloads(0).proto_payload().value()));
  ASSERT_TRUE(reply_0.has_response());
  EXPECT_EQ(reply_0.response().response_index(), 0);
  EXPECT_EQ(reply_0.response().total_responses(), 2);
  EXPECT_TRUE(VerifyProbeResponsePayload(*probe_request, reply_0.response()));

  // Second response (`delay_ms = 150`) must not fire early.
  task_environment_.FastForwardBy(base::Milliseconds(100));
  for (const network::TestURLLoaderFactory::PendingRequest& pending :
       *test_url_loader_factory_.pending_requests()) {
    EXPECT_NE(pending.request.url, GURL(kTestSendSessionMessageEndpoint));
  }

  // Advancing past 150 ms dispatches the delayed response while still
  // preserving `responding_to_sequence_number = 2`.
  task_environment_.FastForwardBy(base::Milliseconds(50));
  browser_actuator::SendSessionMessageRequest req_1 = WaitForUpstreamRequest();
  const browser_actuator::ActuatorUpstreamMessage& msg_1 =
      req_1.actuator_upstream_message();
  EXPECT_EQ(msg_1.session_id(), "session-probe-e2e");
  EXPECT_EQ(msg_1.client_sequence_number(), 3);
  ASSERT_TRUE(msg_1.has_responding_to_sequence_number());
  EXPECT_EQ(msg_1.responding_to_sequence_number(), 2);
  ASSERT_EQ(msg_1.typed_payloads_size(), 1);
  EXPECT_EQ(msg_1.typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_PROBE);
  EXPECT_EQ(msg_1.typed_payloads(0).proto_payload().type_url(),
            ExpectedTypeUrl(PayloadType::kProbe));

  browser_actuator::TransportProbe reply_1;
  ASSERT_TRUE(
      reply_1.ParseFromString(msg_1.typed_payloads(0).proto_payload().value()));
  ASSERT_TRUE(reply_1.has_response());
  EXPECT_EQ(reply_1.response().response_index(), 1);
  EXPECT_EQ(reply_1.response().total_responses(), 2);
  EXPECT_TRUE(VerifyProbeResponsePayload(*probe_request, reply_1.response()));
}

TEST_F(TransportServiceIntegrationTest,
       ForwardsProtoStreamFeatureParametersToStreamClient) {
  service_.reset();
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kBrowserActuatorChannelEnabled,
      {{"proto_stream_base_reconnection_time", "7s"},
       {"proto_stream_max_reconnection_time", "10s"},
       {"proto_stream_stall_timeout", "15s"}});

  TransportServiceConfig config;
  config.watch_sessions_endpoint = GURL(kTestWatchSessionsEndpoint);
  config.send_session_message_endpoint = GURL(kTestSendSessionMessageEndpoint);
  service_ = std::make_unique<TransportServiceImpl>(
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_),
      identity_test_env_.identity_manager(), std::move(config));

  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  ASSERT_NE(service_->CreateSession("session-feature-params",
                                    InitIngressSource::kUnspecified),
            nullptr);
  stream_server.WaitForConnection();
  EXPECT_EQ(stream_server.connection_count(), 1);

  // Stall timeout is configured to 15s (rather than the 2m default), followed
  // by a 7s base reconnection delay (rather than the 3s default).
  task_environment_.FastForwardBy(base::Seconds(15));
  EXPECT_EQ(stream_server.connection_count(), 1);

  task_environment_.FastForwardBy(base::Seconds(6));
  EXPECT_EQ(stream_server.connection_count(), 1);

  task_environment_.FastForwardBy(base::Seconds(1));
  stream_server.WaitForConnection();
  EXPECT_EQ(stream_server.connection_count(), 2);
}

TEST_F(TransportServiceIntegrationTest,
       ResendUpstreamSendsTombstoneForEvictedAndResendsForBuffered) {
  service_.reset();
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeaturesAndParameters(
      {{kBrowserActuatorChannelEnabled, {}},
       {kBrowserActuatorUpstreamReplay,
        {{kUpstreamReplayBufferMaxEntries.name, "4"}}}},
      {});

  TransportServiceConfig config;
  config.watch_sessions_endpoint = GURL(kTestWatchSessionsEndpoint);
  config.send_session_message_endpoint = GURL(kTestSendSessionMessageEndpoint);
  config.record_sessions = true;
  service_ = std::make_unique<TransportServiceImpl>(
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_),
      identity_test_env_.identity_manager(), std::move(config));

  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  TransportSession* session = service_->CreateSession(
      "session-resend-e2e", InitIngressSource::kWatchSessionsStream);
  ASSERT_NE(session, nullptr);
  stream_server.WaitForConnection();

  // Send 45 upstream messages; cap of 4 keeps only 42..45 and evicts 1..41.
  for (int seq = 1; seq <= 45; ++seq) {
    browser_actuator::TransportProbe probe;
    probe.mutable_response()->set_probe_id("p-" + base::NumberToString(seq));
    ASSERT_TRUE(
        session->SendUpstreamMessage(PayloadType::kProbe, probe).has_value());
    browser_actuator::SendSessionMessageRequest sent = WaitForUpstreamRequest();
    ASSERT_EQ(sent.actuator_upstream_message().client_sequence_number(), seq);
  }

  // Inject downstream `ResendUpstream` with `from_sequence_number = 41`.
  browser_actuator::ControlCommand resend_cmd;
  resend_cmd.mutable_resend_upstream()->set_from_sequence_number(41);
  stream_server.PushMessage(
      BuildDownstreamControlMessage("session-resend-e2e", 1, resend_cmd));

  // Expect tombstone for 41 and resends for 42..45, each with
  // `resend_attempt = 1`.
  std::vector<browser_actuator::ActuatorUpstreamMessage> resends;
  for (int i = 0; i < 5; ++i) {
    browser_actuator::SendSessionMessageRequest req = WaitForUpstreamRequest();
    resends.push_back(req.actuator_upstream_message());
  }

  ASSERT_EQ(resends.size(), 5u);
  EXPECT_EQ(resends[0].client_sequence_number(), 41);
  EXPECT_EQ(resends[0].resend_attempt(), 1);
  ASSERT_EQ(resends[0].typed_payloads_size(), 1);
  EXPECT_EQ(resends[0].typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  EXPECT_EQ(resends[0].typed_payloads(0).proto_payload().type_url(),
            ExpectedTypeUrl(PayloadType::kControl));
  {
    browser_actuator::ControlCommand parsed_cmd;
    ASSERT_TRUE(parsed_cmd.ParseFromString(
        resends[0].typed_payloads(0).proto_payload().value()));
    ASSERT_TRUE(parsed_cmd.has_upstream_unavailable());
    EXPECT_EQ(
        parsed_cmd.upstream_unavailable().reason(),
        browser_actuator::ControlCommand::UpstreamUnavailable::REASON_EVICTED);
  }

  for (size_t i = 1; i < resends.size(); ++i) {
    const int64_t expected_seq = 41 + base::checked_cast<int64_t>(i);
    EXPECT_EQ(resends[i].client_sequence_number(), expected_seq);
    EXPECT_EQ(resends[i].resend_attempt(), 1);
    ASSERT_EQ(resends[i].typed_payloads_size(), 1);
    EXPECT_EQ(resends[i].typed_payloads(0).payload_type(),
              browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_PROBE);
    browser_actuator::TransportProbe parsed;
    ASSERT_TRUE(parsed.ParseFromString(
        resends[i].typed_payloads(0).proto_payload().value()));
    EXPECT_EQ(parsed.response().probe_id(),
              "p-" + base::NumberToString(expected_seq));
  }

  // Verify `SessionStreamRecorderFactory` logged resends and tombstones as new
  // upstream entries.
  SessionStreamRecorderFactory* recorder_factory =
      service_->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);
  std::vector<SessionSnapshot> snapshots = recorder_factory->GetAllSessions(
      /*max_events=*/60, /*max_message_bytes=*/8192);
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].total_upstream_messages, 50u);
}

TEST_F(TransportServiceIntegrationTest,
       NewSessionWhileWatchSessionsIsConnectingReplacesInFlightRequest) {
  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  ASSERT_NE(
      service_->CreateSession("session-1", InitIngressSource::kUnspecified),
      nullptr);

  // Wait until the first WatchSessions HTTP request is in flight without
  // sending response headers yet (`IsConnected()` is still false).
  ASSERT_TRUE(WaitFor([&]() {
    return test_url_loader_factory_.pending_requests()->size() == 1u;
  }));

  // Registering a second session while the first stream attempt is still
  // connecting must tear down the stale attempt and issue a new WatchSessions
  // request watching both sessions.
  ASSERT_NE(
      service_->CreateSession("session-2", InitIngressSource::kUnspecified),
      nullptr);

  std::vector<network::TestURLLoaderFactory::PendingRequest>* pending_requests =
      test_url_loader_factory_.pending_requests();
  ASSERT_TRUE(WaitFor([&]() {
    return pending_requests->size() == 2u &&
           !pending_requests->front().client.is_connected();
  }));

  // Drop the cancelled first pending request so `FakeProtoStreamServer`
  // accepts the replacement request.
  pending_requests->erase(pending_requests->begin());

  stream_server.WaitForConnection();
  EXPECT_THAT(
      stream_server.last_watch_request().sessions(),
      testing::UnorderedElementsAre(
          testing::Property(
              &browser_actuator::WatchSessionsRequest::Session::session_id,
              "session-1"),
          testing::Property(
              &browser_actuator::WatchSessionsRequest::Session::session_id,
              "session-2")));
}

TEST_F(TransportServiceIntegrationTest,
       NewSessionDuringReconnectBackoffReconnectsImmediately) {
  FakeProtoStreamServer stream_server(&test_url_loader_factory_,
                                      GURL(kTestWatchSessionsEndpoint));

  ASSERT_NE(
      service_->CreateSession("session-1", InitIngressSource::kUnspecified),
      nullptr);
  stream_server.WaitForConnection();
  EXPECT_EQ(stream_server.connection_count(), 1);

  // Abort the stream so `ProtoStreamClient` enters reconnect backoff
  // (`IsConnected()` is false while the 3s reconnect timer is pending).
  stream_server.AbortWithNetworkError(net::ERR_CONNECTION_RESET);
  ASSERT_TRUE(WaitFor([&]() {
    return channel_impl()->downstream_connection_state() ==
           DownstreamConnectionState::kDisconnected;
  }));

  // Registering a new session must cancel the backoff timer and reconnect
  // immediately without waiting for the 3s delay.
  const base::TimeTicks reconnect_start = base::TimeTicks::Now();
  ASSERT_NE(
      service_->CreateSession("session-2", InitIngressSource::kUnspecified),
      nullptr);
  stream_server.WaitForConnection();
  EXPECT_EQ(base::TimeTicks::Now(), reconnect_start);
  EXPECT_EQ(stream_server.connection_count(), 2);
  EXPECT_THAT(
      stream_server.last_watch_request().sessions(),
      testing::UnorderedElementsAre(
          testing::Property(
              &browser_actuator::WatchSessionsRequest::Session::session_id,
              "session-1"),
          testing::Property(
              &browser_actuator::WatchSessionsRequest::Session::session_id,
              "session-2")));
}

}  // namespace
}  // namespace stream_transport
