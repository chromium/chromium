// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sharing/browser_actuator/browser_actuator_message_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/stream_transport/transport_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/browser_actuator/public/features.h"
#include "components/gcm_driver/common/gcm_message.h"
#include "components/sharing_message/fake_sharing_handler_registry.h"
#include "components/sharing_message/proto/actuator_downstream_message.pb.h"
#include "components/sharing_message/proto/glic_experimental_triggering.pb.h"
#include "components/sharing_message/proto/sharing_message.pb.h"
#include "components/sharing_message/sharing_constants.h"
#include "components/sharing_message/sharing_fcm_handler.h"
#include "components/stream_transport/internal/features.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "components/stream_transport/internal/test_support/fake_proto_stream_server.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/payload_type_mapping.h"
#include "components/stream_transport/public/transport_channel.h"
#include "components/stream_transport/public/transport_handler.h"
#include "components/stream_transport/public/transport_handler_factory.h"
#include "components/stream_transport/public/transport_handler_factory_registry.h"
#include "components/stream_transport/public/transport_service.h"
#include "components/stream_transport/public/transport_session.h"
#include "components/stream_transport/public/transport_session_registry.h"
#include "components/stream_transport/test_support/mock_transport_service.h"
#include "components/stream_transport/test_support/proto_stream/wait_for.h"
#include "content/public/test/browser_task_environment.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/data_element.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class BrowserActuatorMessageHandlerTest : public testing::Test {
 public:
  BrowserActuatorMessageHandlerTest() {
    feature_list_.InitWithFeatures(
        {browser_actuator::kBrowserActuator,
         browser_actuator::kEnableBrowserActuatorForGlicExperimentalTriggering},
        {});
  }

  void SetUp() override {
    mock_service_ = std::make_unique<stream_transport::MockTransportService>();
    handler_ =
        std::make_unique<BrowserActuatorMessageHandler>(mock_service_.get());
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<stream_transport::MockTransportService> mock_service_;
  std::unique_ptr<BrowserActuatorMessageHandler> handler_;
};

class MockTransportSession : public stream_transport::TransportSession {
 public:
  MOCK_METHOD(std::string_view, GetSessionId, (), (const, override));
  MOCK_METHOD(
      (base::expected<void, stream_transport::SendUpstreamMessageError>),
      SendUpstreamMessage,
      (stream_transport::PayloadType payload_type,
       const google::protobuf::MessageLite& message),
      (override));
  MOCK_METHOD(void,
              OnWakeMessage,
              (stream_transport::PayloadType payload_type,
               std::string_view serialized_payload),
              (override));
  MOCK_METHOD(void, Close, (), (override));
};

TEST_F(BrowserActuatorMessageHandlerTest,
       DoesNotCreateSessionWithoutStartSessionPayload) {
  components_sharing_message::SharingMessage message;
  browser_actuator::ActuatorDownstreamMessage* bundled =
      message.mutable_actuator_downstream_message();
  bundled->set_session_id("bundled_session_123");

  EXPECT_CALL(*mock_service_, CreateSession(testing::_, testing::_)).Times(0);
  EXPECT_CALL(*mock_service_, GetSession(testing::_)).Times(0);

  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      done_future;
  handler_->OnMessage(std::move(message), done_future.GetCallback());
  EXPECT_TRUE(done_future.Wait());
  EXPECT_EQ(done_future.Get(), nullptr);
}

TEST_F(BrowserActuatorMessageHandlerTest,
       HandlesActuatorDownstreamMessageWithControlPayload) {
  components_sharing_message::SharingMessage message;
  browser_actuator::ActuatorDownstreamMessage* bundled =
      message.mutable_actuator_downstream_message();
  bundled->set_session_id("bundled_session_123");

  browser_actuator::ControlCommand command;
  command.mutable_start_session();
  const std::string serialized_command = command.SerializeAsString();

  auto* typed_payload = bundled->add_typed_payloads();
  typed_payload->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  typed_payload->mutable_proto_payload()->set_value(serialized_command);

  MockTransportSession mock_session;
  EXPECT_CALL(*mock_service_,
              CreateSession("bundled_session_123",
                            stream_transport::InitIngressSource::kFcmPush))
      .WillOnce(testing::Return(
          static_cast<stream_transport::TransportSession*>(&mock_session)));
  {
    testing::InSequence seq;
    EXPECT_CALL(mock_session,
                OnWakeMessage(stream_transport::PayloadType::kControl,
                              serialized_command));
    EXPECT_CALL(
        mock_session,
        OnWakeMessage(stream_transport::PayloadType::kExperimentalTriggering,
                      ""));
  }

  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      done_future;
  handler_->OnMessage(std::move(message), done_future.GetCallback());
  EXPECT_TRUE(done_future.Wait());
  EXPECT_EQ(done_future.Get(), nullptr);
}

TEST_F(BrowserActuatorMessageHandlerTest,
       HandlesActuatorDownstreamMessageWithDeviceOptInPayload) {
  components_sharing_message::SharingMessage message;
  browser_actuator::ActuatorDownstreamMessage* bundled =
      message.mutable_actuator_downstream_message();
  bundled->set_session_id("bundled_session_123");

  components_sharing_message::GlicExperimentalTriggering triggering;
  triggering.set_context_id("test_context_123");
  triggering.set_glic_experimental_triggering_version(1);
  triggering.mutable_request()->mutable_device_opt_in_request();
  const std::string serialized_triggering = triggering.SerializeAsString();

  auto* typed_payload = bundled->add_typed_payloads();
  typed_payload->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  typed_payload->mutable_proto_payload()->set_value(serialized_triggering);

  MockTransportSession mock_session;
  EXPECT_CALL(*mock_service_, CreateSession(testing::_, testing::_)).Times(0);
  EXPECT_CALL(*mock_service_, GetSession("bundled_session_123"))
      .WillOnce(testing::Return(
          static_cast<stream_transport::TransportSession*>(&mock_session)));
  EXPECT_CALL(
      mock_session,
      OnWakeMessage(stream_transport::PayloadType::kExperimentalTriggering,
                    serialized_triggering));

  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      done_future;
  handler_->OnMessage(std::move(message), done_future.GetCallback());
  EXPECT_TRUE(done_future.Wait());
  EXPECT_EQ(done_future.Get(), nullptr);
}

TEST_F(BrowserActuatorMessageHandlerTest,
       IgnoresTriggerActuationPayloadInFcmMessage) {
  components_sharing_message::SharingMessage message;
  browser_actuator::ActuatorDownstreamMessage* bundled =
      message.mutable_actuator_downstream_message();
  bundled->set_session_id("bundled_session_123");

  components_sharing_message::GlicExperimentalTriggering triggering;
  triggering.set_context_id("test_context_123");
  triggering.set_glic_experimental_triggering_version(1);
  triggering.mutable_request()->mutable_trigger_actuation_request();
  const std::string serialized_triggering = triggering.SerializeAsString();

  auto* typed_payload = bundled->add_typed_payloads();
  typed_payload->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  typed_payload->mutable_proto_payload()->set_value(serialized_triggering);

  EXPECT_CALL(*mock_service_, CreateSession(testing::_, testing::_)).Times(0);
  EXPECT_CALL(*mock_service_, GetSession(testing::_)).Times(0);

  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      done_future;
  handler_->OnMessage(std::move(message), done_future.GetCallback());
  EXPECT_TRUE(done_future.Wait());
  EXPECT_EQ(done_future.Get(), nullptr);
}

void AddControlPayload(browser_actuator::ActuatorDownstreamMessage* bundled,
                       const browser_actuator::ControlCommand& command) {
  auto* typed_payload = bundled->add_typed_payloads();
  typed_payload->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  typed_payload->mutable_proto_payload()->set_value(
      command.SerializeAsString());
}

TEST_F(BrowserActuatorMessageHandlerTest,
       IgnoresNonStartSessionControlAndNonOptInFeaturePayloads) {
  components_sharing_message::SharingMessage message;
  browser_actuator::ActuatorDownstreamMessage* bundled =
      message.mutable_actuator_downstream_message();
  bundled->set_session_id("bundled_session_123");

  browser_actuator::ControlCommand close_command;
  close_command.mutable_close_session();
  AddControlPayload(bundled, close_command);

  browser_actuator::ControlCommand start_command;
  start_command.mutable_start_session();
  const std::string serialized_start = start_command.SerializeAsString();
  AddControlPayload(bundled, start_command);

  components_sharing_message::GlicExperimentalTriggering opt_in_triggering;
  opt_in_triggering.mutable_request()->mutable_device_opt_in_request();
  const std::string serialized_opt_in = opt_in_triggering.SerializeAsString();
  auto* opt_in_payload = bundled->add_typed_payloads();
  opt_in_payload->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  opt_in_payload->mutable_proto_payload()->set_value(serialized_opt_in);

  components_sharing_message::GlicExperimentalTriggering actuate_triggering;
  actuate_triggering.mutable_request()->mutable_trigger_actuation_request();
  auto* triggering_payload = bundled->add_typed_payloads();
  triggering_payload->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  triggering_payload->mutable_proto_payload()->set_value(
      actuate_triggering.SerializeAsString());

  auto* actuation_payload = bundled->add_typed_payloads();
  actuation_payload->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_ACTUATION);
  actuation_payload->mutable_proto_payload()->set_value("actuation-bytes");

  // A duplicate StartSession control command in the same bundle returns nullptr
  // from CreateSession() and stops processing.
  AddControlPayload(bundled, start_command);

  MockTransportSession mock_session;
  auto* session =
      static_cast<stream_transport::TransportSession*>(&mock_session);
  EXPECT_CALL(*mock_service_,
              CreateSession("bundled_session_123",
                            stream_transport::InitIngressSource::kFcmPush))
      .WillOnce(testing::Return(session))
      .WillOnce(testing::Return(nullptr));
  EXPECT_CALL(*mock_service_, GetSession("bundled_session_123"))
      .WillOnce(testing::Return(session));
  {
    testing::InSequence seq;
    EXPECT_CALL(mock_session,
                OnWakeMessage(stream_transport::PayloadType::kControl,
                              serialized_start))
        .Times(1);
    EXPECT_CALL(mock_session,
                OnWakeMessage(
                    stream_transport::PayloadType::kExperimentalTriggering, ""))
        .Times(1);
    EXPECT_CALL(
        mock_session,
        OnWakeMessage(stream_transport::PayloadType::kExperimentalTriggering,
                      serialized_opt_in))
        .Times(1);
  }
  EXPECT_CALL(
      mock_session,
      OnWakeMessage(stream_transport::PayloadType::kActuation, testing::_))
      .Times(0);

  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      done_future;
  handler_->OnMessage(std::move(message), done_future.GetCallback());
  EXPECT_TRUE(done_future.Wait());
  EXPECT_EQ(done_future.Get(), nullptr);
}

TEST_F(BrowserActuatorMessageHandlerTest,
       SkipsExperimentalTriggeringPayloadWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_triggering;
  disabled_triggering.InitAndDisableFeature(
      browser_actuator::kEnableBrowserActuatorForGlicExperimentalTriggering);

  components_sharing_message::SharingMessage message;
  browser_actuator::ActuatorDownstreamMessage* bundled =
      message.mutable_actuator_downstream_message();
  bundled->set_session_id("bundled_session_123");

  browser_actuator::ControlCommand start_command;
  start_command.mutable_start_session();
  const std::string serialized_start = start_command.SerializeAsString();
  AddControlPayload(bundled, start_command);

  components_sharing_message::GlicExperimentalTriggering opt_in_triggering;
  opt_in_triggering.mutable_request()->mutable_device_opt_in_request();
  auto* triggering_payload = bundled->add_typed_payloads();
  triggering_payload->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  triggering_payload->mutable_proto_payload()->set_value(
      opt_in_triggering.SerializeAsString());

  MockTransportSession mock_session;
  EXPECT_CALL(*mock_service_,
              CreateSession("bundled_session_123",
                            stream_transport::InitIngressSource::kFcmPush))
      .WillOnce(testing::Return(
          static_cast<stream_transport::TransportSession*>(&mock_session)));
  EXPECT_CALL(*mock_service_, GetSession(testing::_)).Times(0);
  EXPECT_CALL(
      mock_session,
      OnWakeMessage(stream_transport::PayloadType::kControl, serialized_start))
      .Times(1);
  EXPECT_CALL(
      mock_session,
      OnWakeMessage(stream_transport::PayloadType::kExperimentalTriggering,
                    testing::_))
      .Times(0);

  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      done_future;
  handler_->OnMessage(std::move(message), done_future.GetCallback());
  EXPECT_TRUE(done_future.Wait());
  EXPECT_EQ(done_future.Get(), nullptr);
}

TEST_F(BrowserActuatorMessageHandlerTest, IgnoresNonZeroSequenceNumber) {
  EXPECT_CALL(*mock_service_, CreateSession(testing::_, testing::_)).Times(0);
  EXPECT_CALL(*mock_service_, GetSession(testing::_)).Times(0);

  components_sharing_message::SharingMessage message;
  browser_actuator::ActuatorDownstreamMessage* bundled =
      message.mutable_actuator_downstream_message();
  bundled->set_session_id("bundled_session_123");
  bundled->set_sequence_number(1);
  browser_actuator::ControlCommand start_command;
  start_command.mutable_start_session();
  AddControlPayload(bundled, start_command);

  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      done_future;
  handler_->OnMessage(std::move(message), done_future.GetCallback());
  EXPECT_TRUE(done_future.Wait());
  EXPECT_EQ(done_future.Get(), nullptr);
}

TEST_F(BrowserActuatorMessageHandlerTest,
       HandlesActuatorDownstreamMessageWithReconnectSessionPayload) {
  components_sharing_message::SharingMessage message;
  auto* bundled = message.mutable_actuator_downstream_message();
  bundled->set_session_id("bundled_session_123");
  browser_actuator::ControlCommand cmd;
  cmd.mutable_reconnect_session();
  AddControlPayload(bundled, cmd);
  cmd.mutable_start_session();
  AddControlPayload(bundled, cmd);
  EXPECT_CALL(*mock_service_, ReconnectSession("bundled_session_123"));
  EXPECT_CALL(*mock_service_, CreateSession(testing::_, testing::_)).Times(0);
  EXPECT_CALL(*mock_service_, GetSession(testing::_)).Times(0);
  base::test::TestFuture<
      std::unique_ptr<components_sharing_message::ResponseMessage>>
      done_future;
  handler_->OnMessage(std::move(message), done_future.GetCallback());
  EXPECT_EQ(done_future.Take(), nullptr);
}

// End-to-end integration test: verifies that when an FCM
// `gcm::IncomingMessage` carrying a `SharingMessage` arrives at
// `SharingFCMHandler`, `BrowserActuatorMessageHandler` provisions the real
// `TransportService`, starts the downstream transport channel, and sends
// the `StartSessionAck` upstream.
class BrowserActuatorFcmIntegrationTest : public testing::Test {
 protected:
  BrowserActuatorFcmIntegrationTest() {
    feature_list_.InitWithFeatures(
        {browser_actuator::kBrowserActuator,
         stream_transport::kBrowserActuatorChannelEnabled,
         browser_actuator::kBrowserActuatorInternals,
         browser_actuator::kEnableBrowserActuatorForGlicExperimentalTriggering},
        {});
  }

  void SetUp() override {
    TestingProfile::Builder builder;
    builder.SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment(builder);
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    identity_adaptor_->identity_test_env()->MakePrimaryAccountAvailable(
        "user@example.com", signin::ConsentLevel::kSignin);
    identity_adaptor_->identity_test_env()->SetAutomaticIssueOfAccessTokens(
        true);

    handler_ = std::make_unique<BrowserActuatorMessageHandler>(
        stream_transport::TransportServiceFactory::GetForProfile(
            profile_.get()));
    handler_registry_.SetSharingHandler(
        components_sharing_message::SharingMessage::kActuatorDownstreamMessage,
        handler_.get());
    fcm_handler_ = std::make_unique<SharingFCMHandler>(
        /*gcm_driver=*/nullptr, /*message_sender=*/nullptr, &handler_registry_);
  }

  void TearDown() override {
    fcm_handler_.reset();
    handler_.reset();
    identity_adaptor_.reset();
    profile_.reset();
  }

  browser_actuator::SendSessionMessageRequest WaitForUpstreamRequest() {
    const GURL upstream_url = browser_actuator::GetSendSessionMessageEndpoint();
    browser_actuator::SendSessionMessageRequest parsed;
    bool received = stream_transport::WaitFor([&]() {
      auto* pending = test_url_loader_factory_.pending_requests();
      for (const auto& req : *pending) {
        if (req.request.url == upstream_url) {
          std::string body = network::GetUploadData(req.request);
          EXPECT_TRUE(parsed.ParseFromString(body));
          browser_actuator::SendSessionMessageResponse resp;
          test_url_loader_factory_.SimulateResponseForPendingRequest(
              upstream_url.spec(), resp.SerializeAsString(), net::HTTP_OK,
              network::TestURLLoaderFactory::kUrlMatchPrefix);
          return true;
        }
      }
      return false;
    });
    EXPECT_TRUE(received);
    return parsed;
  }

  void DeliverFcmControlCommand(
      std::string_view session_id,
      const browser_actuator::ControlCommand& command) {
    components_sharing_message::SharingMessage sharing_msg;
    auto* bundled = sharing_msg.mutable_actuator_downstream_message();
    bundled->set_session_id(std::string(session_id));
    AddControlPayload(bundled, command);
    gcm::IncomingMessage fcm_msg;
    fcm_msg.message_id = "0:fcm-control";
    ASSERT_TRUE(sharing_msg.SerializeToString(&fcm_msg.raw_data));
    fcm_handler_->OnMessage(kSharingFCMAppID, fcm_msg);
  }

  // Returns the session that chrome://browser-actuator-internals recorded for
  // `session_id`, or `std::nullopt` if there is none.
  std::optional<stream_transport::SessionSnapshot> GetRecordedSession(
      std::string_view session_id) {
    stream_transport::TransportService* service =
        stream_transport::TransportServiceFactory::GetForProfile(
            profile_.get());
    if (!service || !service->GetStreamRecorderFactory()) {
      return std::nullopt;
    }
    for (auto& session : service->GetStreamRecorderFactory()->GetAllSessions(
             /*max_events=*/10, /*max_message_bytes=*/8 * 1024)) {
      if (session.session_id == session_id) {
        return std::move(session);
      }
    }
    return std::nullopt;
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
  FakeSharingHandlerRegistry handler_registry_;
  std::unique_ptr<BrowserActuatorMessageHandler> handler_;
  std::unique_ptr<SharingFCMHandler> fcm_handler_;
};

TEST_F(BrowserActuatorFcmIntegrationTest,
       FcmStartSessionStartsChannelAndSendsStartSessionAck) {
  base::HistogramTester histogram_tester;
  stream_transport::FakeProtoStreamServer stream_server(
      &test_url_loader_factory_, browser_actuator::GetWatchSessionsEndPoint());

  components_sharing_message::SharingMessage sharing_msg;
  auto* bundled = sharing_msg.mutable_actuator_downstream_message();
  bundled->set_session_id("fcm-session-1");
  bundled->set_sequence_number(0);
  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  auto* typed = bundled->add_typed_payloads();
  typed->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  typed->mutable_proto_payload()->set_type_url(
      std::string(stream_transport::ExpectedTypeUrl(
          stream_transport::PayloadType::kControl)));
  typed->mutable_proto_payload()->set_value(start_cmd.SerializeAsString());

  gcm::IncomingMessage fcm_msg;
  fcm_msg.message_id = "0:1563805165426489%0bb84dcff9fd7ecd";
  ASSERT_TRUE(sharing_msg.SerializeToString(&fcm_msg.raw_data));

  fcm_handler_->OnMessage(kSharingFCMAppID, fcm_msg);

  // 1. Verify the downstream channel started for the session.
  stream_server.WaitForConnection();
  ASSERT_EQ(stream_server.last_watch_request().sessions_size(), 1);
  EXPECT_EQ(stream_server.last_watch_request().sessions(0).session_id(),
            "fcm-session-1");

  // 2. Verify StartSessionAck was sent upstream.
  browser_actuator::SendSessionMessageRequest upstream_req =
      WaitForUpstreamRequest();
  const auto& upstream_msg = upstream_req.actuator_upstream_message();
  EXPECT_EQ(upstream_msg.session_id(), "fcm-session-1");
  EXPECT_EQ(upstream_msg.client_sequence_number(), 1);
  EXPECT_TRUE(upstream_msg.has_responding_to_sequence_number());
  EXPECT_EQ(upstream_msg.responding_to_sequence_number(), 0);
  ASSERT_EQ(upstream_msg.typed_payloads_size(), 1);
  EXPECT_EQ(upstream_msg.typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  browser_actuator::ControlCommand ack_cmd;
  ASSERT_TRUE(ack_cmd.ParseFromString(
      upstream_msg.typed_payloads(0).proto_payload().value()));
  EXPECT_TRUE(ack_cmd.has_start_session_ack());
  histogram_tester.ExpectUniqueSample(
      "StreamTransport.InitIngressSource",
      stream_transport::InitIngressSource::kFcmPush, 1);

  stream_transport::TransportService* service =
      stream_transport::TransportServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(service, nullptr);

  // chrome://browser-actuator-internals records the session from the FCM
  // wake-up on: the `StartSession` it carried, then the `StartSessionAck`.
  std::optional<stream_transport::SessionSnapshot> recorded =
      GetRecordedSession("fcm-session-1");
  ASSERT_TRUE(recorded.has_value());
  EXPECT_EQ(recorded->total_downstream_messages, 2u);
  EXPECT_EQ(recorded->total_upstream_messages, 1u);
  ASSERT_EQ(recorded->events.size(), 3u);
  EXPECT_TRUE(recorded->events[0].is_downstream);
  EXPECT_THAT(recorded->events[0].payload_types,
              testing::ElementsAre("Control"));
  EXPECT_FALSE(recorded->events[1].is_downstream);
  EXPECT_THAT(recorded->events[1].payload_types,
              testing::ElementsAre("Control"));
  EXPECT_TRUE(recorded->events[2].is_downstream);
  EXPECT_THAT(recorded->events[2].payload_types,
              testing::ElementsAre("ExperimentalTriggering"));

  // 3. Verify the started stream delivers subsequent downstream CloseSession.
  browser_actuator::ActuatorDownstreamMessage close_msg;
  close_msg.set_session_id("fcm-session-1");
  close_msg.set_sequence_number(1);
  browser_actuator::ControlCommand close_cmd;
  close_cmd.mutable_close_session();
  auto* close_typed = close_msg.add_typed_payloads();
  close_typed->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  close_typed->mutable_proto_payload()->set_type_url(
      std::string(stream_transport::ExpectedTypeUrl(
          stream_transport::PayloadType::kControl)));
  close_typed->mutable_proto_payload()->set_value(
      close_cmd.SerializeAsString());
  stream_server.PushMessage(close_msg);

  EXPECT_TRUE(stream_transport::WaitFor([&]() {
    return service->GetChannel()->GetSessionRegistry()->GetSession(
               "fcm-session-1") == nullptr;
  }));
}

class EchoTriggeringHandler : public stream_transport::TransportHandler {
 public:
  explicit EchoTriggeringHandler(stream_transport::TransportSession* session)
      : session_(session) {}
  void OnMessage(stream_transport::PayloadType payload_type,
                 std::string_view serialized_payload) override {
    components_sharing_message::GlicExperimentalTriggering parsed;
    ASSERT_TRUE(parsed.ParseFromString(std::string(serialized_payload)));
    components_sharing_message::GlicExperimentalTriggering reply;
    reply.set_context_id("ack:" + parsed.context_id());
    EXPECT_TRUE(session_->SendUpstreamMessage(payload_type, reply).has_value());
  }

 private:
  raw_ptr<stream_transport::TransportSession> session_;
};

class EchoTriggeringFactory : public stream_transport::TransportHandlerFactory {
 public:
  stream_transport::FactoryId GetFactoryId() const override {
    return stream_transport::FactoryId::kExperimentalTriggering;
  }
  std::vector<stream_transport::PayloadType> GetSupportedPayloadTypes()
      const override {
    return {stream_transport::PayloadType::kExperimentalTriggering};
  }
  std::unique_ptr<stream_transport::TransportHandler> OnNewSession(
      stream_transport::TransportSession* session) override {
    return std::make_unique<EchoTriggeringHandler>(session);
  }
};

TEST_F(BrowserActuatorFcmIntegrationTest,
       FcmDeviceOptInStartsChannelAndSendsUpstreamReply) {
  stream_transport::FakeProtoStreamServer stream_server(
      &test_url_loader_factory_, browser_actuator::GetWatchSessionsEndPoint());
  stream_transport::TransportService* service =
      stream_transport::TransportServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(service, nullptr);
  EchoTriggeringFactory triggering_factory;
  service->GetChannel()->GetHandlerFactoryRegistry()->RegisterFactory(
      &triggering_factory);
  base::ScopedClosureRunner unregister_runner(base::BindOnce(
      [](stream_transport::TransportService* s,
         stream_transport::TransportHandlerFactory* f) {
        s->GetChannel()->GetHandlerFactoryRegistry()->UnregisterFactory(f);
      },
      service, &triggering_factory));

  components_sharing_message::SharingMessage sharing_msg;
  auto* bundled = sharing_msg.mutable_actuator_downstream_message();
  bundled->set_session_id("glic-fcm-optin-1");
  bundled->set_sequence_number(0);

  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  auto* start_typed = bundled->add_typed_payloads();
  start_typed->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  start_typed->mutable_proto_payload()->set_type_url(
      std::string(stream_transport::ExpectedTypeUrl(
          stream_transport::PayloadType::kControl)));
  start_typed->mutable_proto_payload()->set_value(
      start_cmd.SerializeAsString());

  components_sharing_message::GlicExperimentalTriggering triggering;
  triggering.set_context_id("glic-fcm-optin-1");
  triggering.set_glic_experimental_triggering_version(1);
  triggering.mutable_request()->mutable_device_opt_in_request();

  auto* typed = bundled->add_typed_payloads();
  typed->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  typed->mutable_proto_payload()->set_type_url(
      std::string(stream_transport::ExpectedTypeUrl(
          stream_transport::PayloadType::kExperimentalTriggering)));
  typed->mutable_proto_payload()->set_value(triggering.SerializeAsString());

  gcm::IncomingMessage fcm_msg;
  fcm_msg.message_id = "0:1563805165426489%0bb84dcff9fd7ecd";
  ASSERT_TRUE(sharing_msg.SerializeToString(&fcm_msg.raw_data));

  fcm_handler_->OnMessage(kSharingFCMAppID, fcm_msg);

  stream_server.WaitForConnection();
  ASSERT_EQ(stream_server.last_watch_request().sessions_size(), 1);
  EXPECT_EQ(stream_server.last_watch_request().sessions(0).session_id(),
            "glic-fcm-optin-1");

  // 1. Wait for `StartSessionAck` from the `StartSession` control payload.
  browser_actuator::SendSessionMessageRequest ack_req =
      WaitForUpstreamRequest();
  EXPECT_EQ(ack_req.actuator_upstream_message().session_id(),
            "glic-fcm-optin-1");

  // 2. Wait for the wake-up `ExperimentalTriggering` reply triggered by
  // `StartSession`.
  browser_actuator::SendSessionMessageRequest wake_reply_req =
      WaitForUpstreamRequest();
  const auto& wake_msg = wake_reply_req.actuator_upstream_message();
  EXPECT_EQ(wake_msg.session_id(), "glic-fcm-optin-1");
  ASSERT_EQ(wake_msg.typed_payloads_size(), 1);
  EXPECT_EQ(
      wake_msg.typed_payloads(0).payload_type(),
      browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  components_sharing_message::GlicExperimentalTriggering wake_reply;
  ASSERT_TRUE(wake_reply.ParseFromString(
      wake_msg.typed_payloads(0).proto_payload().value()));
  EXPECT_EQ(wake_reply.context_id(), "ack:");

  // 3. Wait for the `DeviceOptInRequest` reply triggered from the FCM message.
  browser_actuator::SendSessionMessageRequest upstream_req =
      WaitForUpstreamRequest();
  const auto& upstream_msg = upstream_req.actuator_upstream_message();
  EXPECT_EQ(upstream_msg.session_id(), "glic-fcm-optin-1");
  EXPECT_FALSE(upstream_msg.has_responding_to_sequence_number());
  ASSERT_EQ(upstream_msg.typed_payloads_size(), 1);
  EXPECT_EQ(
      upstream_msg.typed_payloads(0).payload_type(),
      browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  components_sharing_message::GlicExperimentalTriggering reply;
  ASSERT_TRUE(reply.ParseFromString(
      upstream_msg.typed_payloads(0).proto_payload().value()));
  EXPECT_EQ(reply.context_id(), "ack:glic-fcm-optin-1");
}

TEST_F(BrowserActuatorFcmIntegrationTest,
       FcmIgnoresBundledTriggerActuationAndDeliversViaStream) {
  stream_transport::FakeProtoStreamServer stream_server(
      &test_url_loader_factory_, browser_actuator::GetWatchSessionsEndPoint());
  stream_transport::TransportService* service =
      stream_transport::TransportServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(service, nullptr);
  EchoTriggeringFactory triggering_factory;
  service->GetChannel()->GetHandlerFactoryRegistry()->RegisterFactory(
      &triggering_factory);
  base::ScopedClosureRunner unregister_runner(base::BindOnce(
      [](stream_transport::TransportService* s,
         stream_transport::TransportHandlerFactory* f) {
        s->GetChannel()->GetHandlerFactoryRegistry()->UnregisterFactory(f);
      },
      service, &triggering_factory));

  components_sharing_message::SharingMessage sharing_msg;
  auto* bundled = sharing_msg.mutable_actuator_downstream_message();
  bundled->set_session_id("glic-fcm-session-1");
  bundled->set_sequence_number(0);

  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  auto* start_typed = bundled->add_typed_payloads();
  start_typed->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  start_typed->mutable_proto_payload()->set_type_url(
      std::string(stream_transport::ExpectedTypeUrl(
          stream_transport::PayloadType::kControl)));
  start_typed->mutable_proto_payload()->set_value(
      start_cmd.SerializeAsString());

  components_sharing_message::GlicExperimentalTriggering triggering;
  triggering.set_context_id("glic-fcm-session-1");
  triggering.set_glic_experimental_triggering_version(1);
  triggering.mutable_request()->mutable_trigger_actuation_request();

  auto* typed = bundled->add_typed_payloads();
  typed->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  typed->mutable_proto_payload()->set_type_url(
      std::string(stream_transport::ExpectedTypeUrl(
          stream_transport::PayloadType::kExperimentalTriggering)));
  typed->mutable_proto_payload()->set_value(triggering.SerializeAsString());

  gcm::IncomingMessage fcm_msg;
  fcm_msg.message_id = "0:1563805165426489%0bb84dcff9fd7ece";
  ASSERT_TRUE(sharing_msg.SerializeToString(&fcm_msg.raw_data));

  fcm_handler_->OnMessage(kSharingFCMAppID, fcm_msg);

  stream_server.WaitForConnection();
  ASSERT_EQ(stream_server.last_watch_request().sessions_size(), 1);
  EXPECT_EQ(stream_server.last_watch_request().sessions(0).session_id(),
            "glic-fcm-session-1");

  // 1. Wait for `StartSessionAck` and the wake-up `ExperimentalTriggering`
  // reply from the `StartSession` control payload, and verify that the bundled
  // `TriggerActuationRequest` payload in the FCM message was ignored.
  browser_actuator::SendSessionMessageRequest ack_req =
      WaitForUpstreamRequest();
  EXPECT_EQ(ack_req.actuator_upstream_message().session_id(),
            "glic-fcm-session-1");
  browser_actuator::SendSessionMessageRequest wake_reply_req =
      WaitForUpstreamRequest();
  EXPECT_EQ(wake_reply_req.actuator_upstream_message().session_id(),
            "glic-fcm-session-1");

  std::optional<stream_transport::SessionSnapshot> recorded_wake =
      GetRecordedSession("glic-fcm-session-1");
  ASSERT_TRUE(recorded_wake.has_value());
  EXPECT_EQ(recorded_wake->total_downstream_messages, 2u);
  EXPECT_EQ(recorded_wake->total_upstream_messages, 2u);

  // 2. Deliver the `TriggerActuationRequest` payload over the One Platform
  // `WatchSessions` stream (`sequence_number = 1`) and verify the upstream
  // reply.
  browser_actuator::ActuatorDownstreamMessage stream_msg;
  stream_msg.set_session_id("glic-fcm-session-1");
  stream_msg.set_sequence_number(1);
  *stream_msg.add_typed_payloads() = *typed;
  stream_server.PushMessage(stream_msg);

  browser_actuator::SendSessionMessageRequest upstream_req =
      WaitForUpstreamRequest();
  const auto& upstream_msg = upstream_req.actuator_upstream_message();
  EXPECT_EQ(upstream_msg.session_id(), "glic-fcm-session-1");
  EXPECT_FALSE(upstream_msg.has_responding_to_sequence_number());
  ASSERT_EQ(upstream_msg.typed_payloads_size(), 1);
  EXPECT_EQ(
      upstream_msg.typed_payloads(0).payload_type(),
      browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  components_sharing_message::GlicExperimentalTriggering reply;
  ASSERT_TRUE(reply.ParseFromString(
      upstream_msg.typed_payloads(0).proto_payload().value()));
  EXPECT_EQ(reply.context_id(), "ack:glic-fcm-session-1");

  // chrome://browser-actuator-internals records the FCM wake-up before the
  // reply that it triggered.
  std::optional<stream_transport::SessionSnapshot> recorded =
      GetRecordedSession("glic-fcm-session-1");
  ASSERT_TRUE(recorded.has_value());
  EXPECT_EQ(recorded->total_downstream_messages, 3u);
  EXPECT_EQ(recorded->total_upstream_messages, 3u);
  ASSERT_EQ(recorded->events.size(), 6u);
  EXPECT_TRUE(recorded->events[0].is_downstream);
  EXPECT_THAT(recorded->events[0].payload_types,
              testing::ElementsAre("Control"));
  EXPECT_FALSE(recorded->events[1].is_downstream);
  EXPECT_THAT(recorded->events[1].payload_types,
              testing::ElementsAre("Control"));
  EXPECT_TRUE(recorded->events[2].is_downstream);
  EXPECT_THAT(recorded->events[2].payload_types,
              testing::ElementsAre("ExperimentalTriggering"));
  EXPECT_FALSE(recorded->events[3].is_downstream);
  EXPECT_THAT(recorded->events[3].payload_types,
              testing::ElementsAre("ExperimentalTriggering"));
  EXPECT_TRUE(recorded->events[4].is_downstream);
  EXPECT_THAT(recorded->events[4].payload_types,
              testing::ElementsAre("ExperimentalTriggering"));
  EXPECT_FALSE(recorded->events[5].is_downstream);
  EXPECT_THAT(recorded->events[5].payload_types,
              testing::ElementsAre("ExperimentalTriggering"));
}

void ExpectControlCommand(
    const browser_actuator::ActuatorUpstreamMessage& msg,
    browser_actuator::ControlCommand::CommandCase expected_case) {
  ASSERT_EQ(msg.typed_payloads_size(), 1);
  const auto& payload = msg.typed_payloads(0);
  EXPECT_EQ(payload.payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  EXPECT_EQ(payload.proto_payload().type_url(),
            stream_transport::ExpectedTypeUrl(
                stream_transport::PayloadType::kControl));
  browser_actuator::ControlCommand cmd;
  ASSERT_TRUE(cmd.ParseFromString(payload.proto_payload().value()));
  EXPECT_EQ(cmd.command_case(), expected_case);
}

TEST_F(BrowserActuatorFcmIntegrationTest,
       FcmReconnectSessionHandlesUnknownAndActiveSessions) {
  using browser_actuator::ControlCommand;
  stream_transport::FakeProtoStreamServer stream_server(
      &test_url_loader_factory_, browser_actuator::GetWatchSessionsEndPoint());
  ControlCommand reconnect_cmd;
  reconnect_cmd.mutable_reconnect_session();

  // Unknown session: sends seq=0 CloseSession without WatchSessions.
  DeliverFcmControlCommand("fcm-restarted-1", reconnect_cmd);
  const auto close_msg = WaitForUpstreamRequest().actuator_upstream_message();
  EXPECT_EQ(close_msg.session_id(), "fcm-restarted-1");
  EXPECT_EQ(close_msg.client_sequence_number(), 0);
  EXPECT_EQ(close_msg.resend_attempt(), 0);
  EXPECT_FALSE(close_msg.has_responding_to_sequence_number());
  ExpectControlCommand(close_msg, ControlCommand::kCloseSession);
  EXPECT_EQ(stream_server.connection_count(), 0);
  EXPECT_FALSE(test_url_loader_factory_.IsPending(
      browser_actuator::GetWatchSessionsEndPoint().spec()));
  auto* service =
      stream_transport::TransportServiceFactory::GetForProfile(profile_.get());
  EXPECT_EQ(service->GetSession("fcm-restarted-1"), nullptr);

  // Active session after seq=1: reconnects WatchSessions at cursor 1 and
  // sends ReconnectSessionAck (seq=2, responding_to=0).
  ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  DeliverFcmControlCommand("fcm-reconnect-1", start_cmd);
  stream_server.WaitForConnection();
  const auto start_ack = WaitForUpstreamRequest().actuator_upstream_message();
  ASSERT_EQ(start_ack.client_sequence_number(), 1);
  browser_actuator::ActuatorDownstreamMessage seq1_msg;
  seq1_msg.set_session_id("fcm-reconnect-1");
  seq1_msg.set_sequence_number(1);
  stream_server.PushMessage(seq1_msg);
  ASSERT_TRUE(stream_transport::WaitFor([&]() {
    std::optional<stream_transport::SessionSnapshot> rec =
        GetRecordedSession("fcm-reconnect-1");
    return rec.has_value() && rec->total_downstream_messages >= 3u;
  }));

  DeliverFcmControlCommand("fcm-reconnect-1", reconnect_cmd);
  stream_server.WaitForConnection();
  EXPECT_EQ(stream_server.connection_count(), 2);
  ASSERT_EQ(stream_server.last_watch_request().sessions_size(), 1);
  const auto& watched = stream_server.last_watch_request().sessions(0);
  EXPECT_EQ(watched.session_id(), "fcm-reconnect-1");
  EXPECT_EQ(watched.last_seen_sequence_number(), 1);
  const auto ack_msg = WaitForUpstreamRequest().actuator_upstream_message();
  EXPECT_EQ(ack_msg.session_id(), "fcm-reconnect-1");
  EXPECT_EQ(ack_msg.client_sequence_number(), 2);
  EXPECT_TRUE(ack_msg.has_responding_to_sequence_number());
  EXPECT_EQ(ack_msg.responding_to_sequence_number(), 0);
  ExpectControlCommand(ack_msg, ControlCommand::kReconnectSessionAck);
}

}  // namespace
