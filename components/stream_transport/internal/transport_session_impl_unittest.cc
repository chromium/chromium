// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/transport_session_impl.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/sharing_message/proto/actuator_downstream_message.pb.h"
#include "components/stream_transport/internal/downstream_message_sequencer.h"
#include "components/stream_transport/internal/features.h"
#include "components/stream_transport/internal/metrics_utils.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/transport_handler_factory_registry_impl.h"
#include "components/stream_transport/internal/transport_session_registry_impl.h"
#include "components/stream_transport/internal/upstream_replay_buffer.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/payload_type_mapping.h"
#include "components/stream_transport/test_support/mock_transport_channel.h"
#include "components/stream_transport/test_support/mock_transport_handler.h"
#include "components/stream_transport/test_support/mock_transport_handler_factory.h"
#include "components/stream_transport/test_support/test_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace stream_transport {
namespace {

constexpr std::string_view kTestPayload = "test-payload";

browser_actuator::ActuatorDownstreamMessage MakeDownstreamMessage(
    browser_actuator::ActuatorDownstreamPayloadType wire_type,
    std::string_view type_url,
    std::string_view value,
    int64_t sequence_number = 1) {
  browser_actuator::ActuatorDownstreamMessage message;
  message.set_session_id("test_session");
  message.set_sequence_number(sequence_number);
  auto* typed = message.add_typed_payloads();
  typed->set_payload_type(wire_type);
  typed->mutable_proto_payload()->set_type_url(std::string(type_url));
  typed->mutable_proto_payload()->set_value(std::string(value));
  return message;
}

browser_actuator::ActuatorDownstreamMessage MakeSequenceOnlyMessage(
    int64_t sequence_number) {
  browser_actuator::ActuatorDownstreamMessage message;
  message.set_session_id("test_session");
  message.set_sequence_number(sequence_number);
  return message;
}

TEST(TransportSessionImplTest, GetSessionId) {
  MockTransportChannel channel;
  TransportSessionImpl session("test_session", channel.GetWeakPtr());
  EXPECT_EQ(session.GetSessionId(), "test_session");
}

TEST(TransportSessionImplTest, SendUpstreamMessage) {
  MockTransportChannel channel;
  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  EXPECT_CALL(channel, SendUpstreamMessage(
                           "test_session", PayloadType::kUnspecified,
                           testing::Ref(command), std::optional<int64_t>()));
  EXPECT_TRUE(session.SendUpstreamMessage(PayloadType::kUnspecified, command)
                  .has_value());
}

TEST(TransportSessionImplTest,
     SendUpstreamControlMessageDuringDownstreamDispatchSetsRespondingToSeq) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory control_factory({PayloadType::kControl});
  MockTransportHandlerFactory feature_factory(
      {PayloadType::kExperimentalTriggering}, kTestFactoryId2);
  registry.RegisterFactory(&control_factory);
  registry.RegisterFactory(&feature_factory);

  auto control_handler = std::make_unique<MockTransportHandler>(&session);
  MockTransportHandler* control_handler_ptr = control_handler.get();
  EXPECT_CALL(control_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(control_handler)));

  auto feature_handler = std::make_unique<MockTransportHandler>(&session);
  MockTransportHandler* feature_handler_ptr = feature_handler.get();
  EXPECT_CALL(feature_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(feature_handler)));

  browser_actuator::ControlCommand ack;
  ack.mutable_start_session_ack();

  EXPECT_CALL(*control_handler_ptr, OnMessage)
      .WillOnce([&](PayloadType, std::string_view) {
        EXPECT_TRUE(session.SendUpstreamMessage(PayloadType::kControl, ack)
                        .has_value());
      });
  EXPECT_CALL(*feature_handler_ptr, OnMessage)
      .WillOnce([&](PayloadType, std::string_view) {
        EXPECT_TRUE(
            session
                .SendUpstreamMessage(PayloadType::kExperimentalTriggering, ack)
                .has_value());
      });

  // Control reply during ProcessDownstreamMessage attaches sequence_number 1.
  EXPECT_CALL(channel, SendUpstreamMessage(
                           "test_session", PayloadType::kControl,
                           testing::Ref(ack), std::optional<int64_t>(1)));
  // Non-control reply omits responding_to_sequence_number.
  EXPECT_CALL(channel, SendUpstreamMessage(
                           "test_session", PayloadType::kExperimentalTriggering,
                           testing::Ref(ack), std::optional<int64_t>()));

  browser_actuator::ActuatorDownstreamMessage downstream =
      MakeDownstreamMessage(
          browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
          ExpectedTypeUrl(PayloadType::kControl), "payload",
          /*sequence_number=*/1);
  auto* feature_payload = downstream.add_typed_payloads();
  feature_payload->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  feature_payload->mutable_proto_payload()->set_type_url(
      std::string(ExpectedTypeUrl(PayloadType::kExperimentalTriggering)));
  feature_payload->mutable_proto_payload()->set_value("payload");

  EXPECT_OK(session.ProcessDownstreamMessage(downstream));
}

TEST(TransportSessionImplTest,
     SendUpstreamProbeMessageDuringDownstreamDispatchSetsRespondingToSeq) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory probe_factory({PayloadType::kProbe},
                                            FactoryId::kProbe);
  registry.RegisterFactory(&probe_factory);

  auto probe_handler = std::make_unique<MockTransportHandler>(&session);
  MockTransportHandler* probe_handler_ptr = probe_handler.get();
  EXPECT_CALL(probe_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(probe_handler)));

  browser_actuator::TransportProbe response_probe;
  response_probe.mutable_response()->set_probe_id("probe-seq");

  EXPECT_CALL(*probe_handler_ptr, OnMessage)
      .WillOnce([&session, &response_probe](PayloadType, std::string_view) {
        EXPECT_TRUE(
            session.SendUpstreamMessage(PayloadType::kProbe, response_probe)
                .has_value());
      });

  EXPECT_CALL(channel, SendUpstreamMessage("test_session", PayloadType::kProbe,
                                           testing::Ref(response_probe),
                                           std::optional<int64_t>(1)));

  browser_actuator::ActuatorDownstreamMessage downstream =
      MakeDownstreamMessage(
          browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_PROBE,
          ExpectedTypeUrl(PayloadType::kProbe), "payload",
          /*sequence_number=*/1);
  EXPECT_OK(session.ProcessDownstreamMessage(downstream));
}

TEST(TransportSessionImplTest, SendUpstreamMessageAfterChannelDestruction) {
  auto channel = std::make_unique<MockTransportChannel>();
  TransportSessionImpl session("test_session", channel->GetWeakPtr());

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  EXPECT_CALL(*channel, SendUpstreamMessage).Times(0);
  channel.reset();
  base::expected<void, SendUpstreamMessageError> result =
      session.SendUpstreamMessage(PayloadType::kUnspecified, command);
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), SendUpstreamMessageError::kChannelDisconnected);
}

TEST(TransportSessionImplTest, ClientSequenceNumbers) {
  MockTransportChannel channel;
  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  EXPECT_EQ(session.client_sequence_number(), 0);

  EXPECT_EQ(session.IncrementClientSequenceNumber(), 1);
  EXPECT_EQ(session.client_sequence_number(), 1);
}

TEST(TransportSessionImplTest, ServerSequenceNumbers) {
  MockTransportChannel channel;
  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  EXPECT_EQ(session.last_seen_sequence_number(), -1);
  EXPECT_FALSE(session.has_last_seen_sequence_number());

  // Out-of-band FCM wake message (sequence 0) advances
  // `last_seen_sequence_number()` to 0.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(0)));
  EXPECT_EQ(session.last_seen_sequence_number(), 0);
  EXPECT_TRUE(session.has_last_seen_sequence_number());

  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(1)));
  EXPECT_EQ(session.last_seen_sequence_number(), 1);
  EXPECT_TRUE(session.has_last_seen_sequence_number());

  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(2)));
  EXPECT_EQ(session.last_seen_sequence_number(), 2);

  // Duplicate sequence numbers (including late sequence 0 retries) are ignored.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(0)));
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(1)));
  EXPECT_EQ(session.last_seen_sequence_number(), 2);

  // Negative sequence numbers are rejected.
  EXPECT_THAT(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(-1)),
              base::test::ErrorIs(
                  DownstreamMessageSequencer::Error::kInvalidSequenceNumber));
  EXPECT_THAT(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(-5)),
              base::test::ErrorIs(
                  DownstreamMessageSequencer::Error::kInvalidSequenceNumber));
  EXPECT_EQ(session.last_seen_sequence_number(), 2);
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageDispatchesZeroSequenceNumberOnce) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);

  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();

  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  const std::string serialized_start = start_cmd.SerializeAsString();

  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));
  EXPECT_CALL(*handler_ptr, OnMessage(PayloadType::kControl, serialized_start))
      .WillOnce([&](PayloadType, std::string_view) {
        EXPECT_EQ(session.last_seen_sequence_number(), 0);
        EXPECT_TRUE(session.has_last_seen_sequence_number());
      });

  // First wake message (sequence 0) is dispatched to the handler and advances
  // `last_seen_sequence_number()` from -1 to 0.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), serialized_start,
      /*sequence_number=*/0)));
  EXPECT_EQ(session.last_seen_sequence_number(), 0);
  EXPECT_TRUE(session.has_last_seen_sequence_number());
  EXPECT_EQ(session.consecutive_invalid_sequence_numbers(), 0u);

  // Duplicate wake message (sequence 0) is dropped without invoking the
  // handler again or incrementing `consecutive_invalid_sequence_numbers()`.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), serialized_start,
      /*sequence_number=*/0)));
  EXPECT_EQ(session.last_seen_sequence_number(), 0);
  EXPECT_TRUE(session.has_last_seen_sequence_number());
  EXPECT_EQ(session.consecutive_invalid_sequence_numbers(), 0u);
}

TEST(TransportSessionImplTest, GetWeakPtr) {
  MockTransportChannel channel;
  auto session = std::make_unique<TransportSessionImpl>("test_session",
                                                        channel.GetWeakPtr());
  base::WeakPtr<TransportSessionImpl> weak_session = session->GetWeakPtr();

  EXPECT_NE(weak_session.get(), nullptr);
  session.reset();
  EXPECT_EQ(weak_session.get(), nullptr);
}

TEST(TransportSessionImplTest, LazyInstantiationAndRouting) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kUnspecified});
  registry.RegisterFactory(&factory);

  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();

  int message_count = 0;
  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));
  EXPECT_CALL(*handler_ptr, OnMessage)
      .WillRepeatedly(
          [&message_count](PayloadType, std::string_view) { message_count++; });

  // First dispatch triggers factory.OnNewSession
  EXPECT_TRUE(session.ProcessPayload(PayloadType::kUnspecified, kTestPayload)
                  .has_value());

  // Second dispatch should reuse the handler (OnNewSession not called again)
  EXPECT_TRUE(session.ProcessPayload(PayloadType::kUnspecified, kTestPayload)
                  .has_value());

  EXPECT_EQ(message_count, 2);
}

TEST(TransportSessionImplTest, HandlerDestroysSessionDuringDispatch) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  auto session = std::make_unique<TransportSessionImpl>("test_session",
                                                        channel.GetWeakPtr());
  TransportSessionImpl* session_ptr = session.get();

  MockTransportHandlerFactory factory1({PayloadType::kUnspecified});
  MockTransportHandlerFactory factory2({PayloadType::kUnspecified},
                                       kTestFactoryId2);
  registry.RegisterFactory(&factory1);
  registry.RegisterFactory(&factory2);

  auto handler1 = std::make_unique<CallbackTransportHandler>(base::BindOnce(
      [](std::unique_ptr<TransportSessionImpl>* s) { s->reset(); }, &session));

  auto handler2 = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr2 = handler2.get();

  EXPECT_CALL(factory1, OnNewSession(session_ptr))
      .WillOnce(testing::Return(std::move(handler1)));
  EXPECT_CALL(factory2, OnNewSession(session_ptr))
      .WillOnce(testing::Return(std::move(handler2)));

  // The second handler must not be called because the loop should break after
  // the session is destroyed.
  EXPECT_CALL(*handler_ptr2, OnMessage).Times(0);

  // This should not crash and should return success.
  EXPECT_TRUE(
      session_ptr->ProcessPayload(PayloadType::kUnspecified, kTestPayload)
          .has_value());
}

TEST(TransportSessionImplTest, ProcessPayloadAfterChannelDestruction) {
  auto channel = std::make_unique<MockTransportChannel>();
  TransportSessionImpl session("test_session", channel->GetWeakPtr());

  channel.reset();
  auto result = session.ProcessPayload(PayloadType::kUnspecified, kTestPayload);
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error(),
            TransportSessionImpl::ProcessPayloadError::kChannelDisconnected);
}

TEST(TransportSessionImplTest, FactoryDestroysSessionDuringOnNewSession) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  auto session = std::make_unique<TransportSessionImpl>("test_session",
                                                        channel.GetWeakPtr());
  TransportSessionImpl* session_ptr = session.get();

  MockTransportHandlerFactory factory({PayloadType::kUnspecified});
  registry.RegisterFactory(&factory);

  // When OnNewSession is called, it deletes the session pointer
  EXPECT_CALL(factory, OnNewSession(session_ptr))
      .WillOnce([&session](TransportSession* s) {
        session.reset();
        return nullptr;
      });

  auto result =
      session_ptr->ProcessPayload(PayloadType::kUnspecified, kTestPayload);
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error(),
            TransportSessionImpl::ProcessPayloadError::kSessionNotFound);
}

TEST(TransportSessionImplTest, MultipleHandlersForSamePayloadType) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory1({PayloadType::kUnspecified});
  MockTransportHandlerFactory factory2({PayloadType::kUnspecified},
                                       kTestFactoryId2);
  registry.RegisterFactory(&factory1);
  registry.RegisterFactory(&factory2);

  auto handler1 = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr1 = handler1.get();
  auto handler2 = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr2 = handler2.get();

  EXPECT_CALL(factory1, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler1)));
  EXPECT_CALL(factory2, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler2)));

  EXPECT_CALL(*handler_ptr1,
              OnMessage(PayloadType::kUnspecified, kTestPayload));
  EXPECT_CALL(*handler_ptr2,
              OnMessage(PayloadType::kUnspecified, kTestPayload));

  EXPECT_TRUE(session.ProcessPayload(PayloadType::kUnspecified, kTestPayload)
                  .has_value());
}

TEST(TransportSessionImplTest, NoFactoriesRegistered) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  auto result = session.ProcessPayload(PayloadType::kUnspecified, kTestPayload);
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error(),
            TransportSessionImpl::ProcessPayloadError::kNoFactoriesRegistered);
}

TEST(TransportSessionImplTest, HandlerInstantiationFailed) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kUnspecified});
  registry.RegisterFactory(&factory);

  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(nullptr));

  auto result = session.ProcessPayload(PayloadType::kUnspecified, kTestPayload);
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error(),
      TransportSessionImpl::ProcessPayloadError::kHandlerInstantiationFailed);
}

TEST(TransportSessionImplTest, ProcessDownstreamMessageRoutesControlCommand) {
  base::HistogramTester histogram_tester;
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);

  browser_actuator::ControlCommand command;
  command.mutable_close_session();
  std::string serialized_command = command.SerializeAsString();

  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();

  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));
  EXPECT_CALL(*handler_ptr,
              OnMessage(PayloadType::kControl, serialized_command));

  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), serialized_command)));

  histogram_tester.ExpectTotalCount("StreamTransport.Downstream.PayloadDropped",
                                    0);
}

// Regression test for crbug.com/560176806.
TEST(TransportSessionImplTest,
     ProcessDownstreamMessageRoutesExperimentalTriggering) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kExperimentalTriggering});
  registry.RegisterFactory(&factory);

  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();

  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));
  EXPECT_CALL(*handler_ptr,
              OnMessage(PayloadType::kExperimentalTriggering, kTestPayload));

  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), kTestPayload)));
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageRoutesMultiplePayloadTypes) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory control_factory({PayloadType::kControl},
                                              FactoryId::kControl);
  MockTransportHandlerFactory triggering_factory(
      {PayloadType::kExperimentalTriggering},
      FactoryId::kExperimentalTriggering);
  registry.RegisterFactory(&control_factory);
  registry.RegisterFactory(&triggering_factory);

  auto control_handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* control_handler_ptr = control_handler.get();
  auto triggering_handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* triggering_handler_ptr = triggering_handler.get();

  EXPECT_CALL(control_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(control_handler)));
  EXPECT_CALL(triggering_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(triggering_handler)));
  EXPECT_CALL(*control_handler_ptr,
              OnMessage(PayloadType::kControl, "control-bytes"));
  EXPECT_CALL(
      *triggering_handler_ptr,
      OnMessage(PayloadType::kExperimentalTriggering, "triggering-bytes"));

  browser_actuator::ActuatorDownstreamMessage message;
  message.set_session_id("test_session");
  message.set_sequence_number(1);
  auto* control = message.add_typed_payloads();
  control->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  control->mutable_proto_payload()->set_type_url(
      ExpectedTypeUrl(PayloadType::kControl));
  control->mutable_proto_payload()->set_value("control-bytes");
  auto* triggering = message.add_typed_payloads();
  triggering->set_payload_type(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING);
  triggering->mutable_proto_payload()->set_type_url(
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering));
  triggering->mutable_proto_payload()->set_value("triggering-bytes");

  EXPECT_OK(session.ProcessDownstreamMessage(message));
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageRejectsMismatchedTypeUrl) {
  base::HistogramTester histogram_tester;
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);

  EXPECT_CALL(factory, OnNewSession).Times(0);

  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), kTestPayload)));

  histogram_tester.ExpectUniqueSample(
      "StreamTransport.Downstream.PayloadDropped",
      DownstreamPayloadDropReason::kTypeUrlMismatch, 1);
}

TEST(TransportSessionImplTest, ProcessDownstreamMessageRejectsEmptyTypeUrl) {
  base::HistogramTester histogram_tester;
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);

  EXPECT_CALL(factory, OnNewSession).Times(0);

  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      /*type_url=*/"", kTestPayload)));

  histogram_tester.ExpectUniqueSample(
      "StreamTransport.Downstream.PayloadDropped",
      DownstreamPayloadDropReason::kTypeUrlMismatch, 1);
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageIgnoresUnknownPayloadType) {
  base::HistogramTester histogram_tester;
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);

  EXPECT_CALL(factory, OnNewSession).Times(0);

  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      static_cast<browser_actuator::ActuatorDownstreamPayloadType>(999),
      /*type_url=*/"", kTestPayload)));

  histogram_tester.ExpectUniqueSample(
      "StreamTransport.Downstream.PayloadDropped",
      DownstreamPayloadDropReason::kUnknownType, 1);
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageIgnoresUnspecifiedPayload) {
  base::HistogramTester histogram_tester;
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kUnspecified});
  registry.RegisterFactory(&factory);

  EXPECT_CALL(factory, OnNewSession).Times(0);

  browser_actuator::ActuatorDownstreamMessage message;
  message.set_session_id("test_session");
  message.set_sequence_number(1);
  auto* typed = message.add_typed_payloads();
  typed->set_payload_type(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_UNSPECIFIED);

  EXPECT_OK(session.ProcessDownstreamMessage(message));

  histogram_tester.ExpectUniqueSample(
      "StreamTransport.Downstream.PayloadDropped",
      DownstreamPayloadDropReason::kUnknownType, 1);
}

TEST(TransportSessionImplTest, ProcessDownstreamMessageReportsMissingHandler) {
  base::HistogramTester histogram_tester;
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), kTestPayload)));

  histogram_tester.ExpectUniqueSample(
      "StreamTransport.Downstream.PayloadDropped",
      DownstreamPayloadDropReason::kNoHandler, 1);
}

TEST(TransportSessionImplTest, ProcessDownstreamMessageReportsDispatchFailure) {
  base::HistogramTester histogram_tester;
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);

  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(nullptr));

  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), kTestPayload)));

  histogram_tester.ExpectUniqueSample(
      "StreamTransport.Downstream.PayloadDropped",
      DownstreamPayloadDropReason::kDispatchFailed, 1);
}

TEST(TransportSessionImplTest, OnWakeMessage) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);

  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();

  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));

  browser_actuator::ControlCommand command;
  command.mutable_close_session();
  const std::string serialized_command = command.SerializeAsString();

  EXPECT_CALL(*handler_ptr,
              OnMessage(PayloadType::kControl, serialized_command));

  session.OnWakeMessage(PayloadType::kControl, serialized_command);
}

TEST(TransportSessionImplTest, OnWakeMessageSetsZeroSequenceForControlReplies) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory control_factory({PayloadType::kControl});
  MockTransportHandlerFactory triggering_factory(
      {PayloadType::kExperimentalTriggering},
      FactoryId::kExperimentalTriggering);
  registry.RegisterFactory(&control_factory);
  registry.RegisterFactory(&triggering_factory);

  auto control_handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* control_handler_ptr = control_handler.get();
  auto triggering_handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* triggering_handler_ptr = triggering_handler.get();

  EXPECT_CALL(control_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(control_handler)));
  EXPECT_CALL(triggering_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(triggering_handler)));

  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  const std::string serialized_start = start_cmd.SerializeAsString();

  EXPECT_CALL(*control_handler_ptr,
              OnMessage(PayloadType::kControl, serialized_start))
      .WillOnce([&](PayloadType, std::string_view) {
        browser_actuator::ControlCommand ack;
        ack.mutable_start_session_ack();
        EXPECT_TRUE(session.SendUpstreamMessage(PayloadType::kControl, ack)
                        .has_value());
      });
  EXPECT_CALL(channel,
              SendUpstreamMessage("test_session", PayloadType::kControl,
                                  testing::_, std::optional<int64_t>(0)));

  session.OnWakeMessage(PayloadType::kControl, serialized_start);

  // Subsequent non-control payload in the same wake bundle does not populate
  // `responding_to_sequence_number`.
  EXPECT_CALL(*triggering_handler_ptr,
              OnMessage(PayloadType::kExperimentalTriggering, "trigger-bytes"))
      .WillOnce([&](PayloadType, std::string_view) {
        browser_actuator::ControlCommand reply;
        EXPECT_TRUE(session
                        .SendUpstreamMessage(
                            PayloadType::kExperimentalTriggering, reply)
                        .has_value());
      });
  EXPECT_CALL(channel, SendUpstreamMessage(
                           "test_session", PayloadType::kExperimentalTriggering,
                           testing::_, std::optional<int64_t>(std::nullopt)));

  session.OnWakeMessage(PayloadType::kExperimentalTriggering, "trigger-bytes");

  // Unsolicited control message sent outside `OnWakeMessage()` has
  // `std::nullopt`.
  browser_actuator::ControlCommand unsolicited;
  EXPECT_CALL(channel, SendUpstreamMessage(
                           "test_session", PayloadType::kControl, testing::_,
                           std::optional<int64_t>(std::nullopt)));
  EXPECT_TRUE(session.SendUpstreamMessage(PayloadType::kControl, unsolicited)
                  .has_value());
}

TEST(TransportSessionImplTest, OnWakeMessageHandlesSessionDestructionSafely) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  auto session = std::make_unique<TransportSessionImpl>("test_session",
                                                        channel.GetWeakPtr());
  TransportSessionImpl* session_ptr = session.get();

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);

  auto handler = std::make_unique<CallbackTransportHandler>(base::BindOnce(
      [](std::unique_ptr<TransportSessionImpl>* s) { s->reset(); }, &session));
  EXPECT_CALL(factory, OnNewSession(session_ptr))
      .WillOnce(testing::Return(std::move(handler)));

  session_ptr->OnWakeMessage(PayloadType::kControl, "close-bytes");
  EXPECT_EQ(session, nullptr);
}

TEST(TransportSessionImplTest,
     OnWakeMessageDeduplicatesWakeAndIgnoresWakeAfterStreamAdvances) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory control_factory({PayloadType::kControl},
                                              FactoryId::kControl);
  MockTransportHandlerFactory triggering_factory(
      {PayloadType::kExperimentalTriggering},
      FactoryId::kExperimentalTriggering);
  MockTransportHandlerFactory actuation_factory({PayloadType::kActuation},
                                                FactoryId::kActuation);
  registry.RegisterFactory(&control_factory);
  registry.RegisterFactory(&triggering_factory);
  registry.RegisterFactory(&actuation_factory);

  std::unique_ptr<MockTransportHandler> control_handler =
      std::make_unique<MockTransportHandler>();
  MockTransportHandler* control_handler_ptr = control_handler.get();
  std::unique_ptr<MockTransportHandler> triggering_handler =
      std::make_unique<MockTransportHandler>();
  MockTransportHandler* triggering_handler_ptr = triggering_handler.get();
  EXPECT_CALL(control_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(control_handler)));
  EXPECT_CALL(triggering_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(triggering_handler)));
  EXPECT_CALL(actuation_factory, OnNewSession).Times(0);

  // First sequence-0 wake via `OnWakeMessage()` is dispatched and advances
  // `last_seen_sequence_number()` to 0.
  EXPECT_CALL(*control_handler_ptr, OnMessage(PayloadType::kControl, "wake-1"))
      .Times(1);
  session.OnWakeMessage(PayloadType::kControl, "wake-1");
  EXPECT_EQ(session.last_seen_sequence_number(), 0);

  // Duplicate sequence-0 wake for the same payload type is ignored.
  EXPECT_CALL(*control_handler_ptr, OnMessage).Times(0);
  session.OnWakeMessage(PayloadType::kControl, "wake-duplicate");

  // Empty wake-up ping and non-empty wake payload of the same payload type are
  // each allowed once before the stream starts, and duplicates of either are
  // ignored.
  EXPECT_CALL(*triggering_handler_ptr,
              OnMessage(PayloadType::kExperimentalTriggering, ""))
      .Times(1);
  EXPECT_CALL(*triggering_handler_ptr,
              OnMessage(PayloadType::kExperimentalTriggering, "opt-in-wake"))
      .Times(1);
  session.OnWakeMessage(PayloadType::kExperimentalTriggering, "");
  session.OnWakeMessage(PayloadType::kExperimentalTriggering, "");
  session.OnWakeMessage(PayloadType::kExperimentalTriggering, "opt-in-wake");
  session.OnWakeMessage(PayloadType::kExperimentalTriggering,
                        "opt-in-wake-dup");

  // A sequence-0 message arriving on the stream after `OnWakeMessage()`
  // already advanced the sequencer to 0 is dropped as a duplicate.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), "stream-seq-0",
      /*sequence_number=*/0)));

  // Once the stream advances to sequence 1, late sequence-0 wake payloads via
  // `OnWakeMessage()` (even for a payload type not yet seen on
  // `OnWakeMessage()`) are ignored.
  EXPECT_CALL(*triggering_handler_ptr,
              OnMessage(PayloadType::kExperimentalTriggering, "stream-seq-1"))
      .Times(1);
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "stream-seq-1",
      /*sequence_number=*/1)));
  EXPECT_EQ(session.last_seen_sequence_number(), 1);

  session.OnWakeMessage(PayloadType::kActuation, "late-wake");
}

TEST(TransportSessionImplTest,
     OnWakeMessageIgnoredAfterOutOfOrderStreamMessageIsBuffered) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory control_factory({PayloadType::kControl},
                                              FactoryId::kControl);
  MockTransportHandlerFactory triggering_factory(
      {PayloadType::kExperimentalTriggering},
      FactoryId::kExperimentalTriggering);
  registry.RegisterFactory(&control_factory);
  registry.RegisterFactory(&triggering_factory);

  std::unique_ptr<MockTransportHandler> control_handler =
      std::make_unique<MockTransportHandler>();
  MockTransportHandler* control_handler_ptr = control_handler.get();
  EXPECT_CALL(control_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(control_handler)));
  EXPECT_CALL(triggering_factory, OnNewSession).Times(0);

  // Initial sequence-0 control wake succeeds.
  EXPECT_CALL(*control_handler_ptr, OnMessage(PayloadType::kControl, "wake-1"))
      .Times(1);
  session.OnWakeMessage(PayloadType::kControl, "wake-1");
  EXPECT_EQ(session.last_seen_sequence_number(), 0);

  // Out-of-order sequence 2 arrives on the stream before sequence 1 and is
  // buffered (so `deliverable` is empty and `last_seen` remains 0).
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), "stream-seq-2",
      /*sequence_number=*/2)));
  EXPECT_EQ(session.last_seen_sequence_number(), 0);

  // A subsequent late `OnWakeMessage()` wake for an unseen payload type must be
  // ignored without hitting `AdvanceLastSeenTo(0)` or dispatching.
  session.OnWakeMessage(PayloadType::kExperimentalTriggering, "late-wake");
}

TEST(TransportSessionImplTest, OnWakeMessageReportsWakeEnvelopeBeforeDispatch) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  std::vector<browser_actuator::ActuatorDownstreamMessage> reported;
  TransportSessionImpl session(
      "test_session", channel.GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](std::string_view session_id,
              const browser_actuator::ActuatorDownstreamMessage& message) {
            EXPECT_EQ(session_id, "test_session");
            reported.push_back(message);
          }));

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);
  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();
  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));

  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  const std::string serialized_start = start_cmd.SerializeAsString();

  // Observers see the wake-up before any handler, so a reply sent from the
  // handler is reported after it.
  EXPECT_CALL(*handler_ptr, OnMessage(PayloadType::kControl, serialized_start))
      .WillOnce([&](PayloadType, std::string_view) {
        EXPECT_EQ(reported.size(), 1u);
      });

  session.OnWakeMessage(PayloadType::kControl, serialized_start);

  ASSERT_EQ(reported.size(), 1u);
  const browser_actuator::ActuatorDownstreamMessage& envelope = reported[0];
  EXPECT_EQ(envelope.session_id(), "test_session");
  EXPECT_EQ(envelope.sequence_number(), 0);
  ASSERT_EQ(envelope.typed_payloads_size(), 1);
  EXPECT_EQ(envelope.typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  EXPECT_EQ(envelope.typed_payloads(0).proto_payload().type_url(),
            ExpectedTypeUrl(PayloadType::kControl));
  EXPECT_EQ(envelope.typed_payloads(0).proto_payload().value(),
            serialized_start);
}

TEST(TransportSessionImplTest, OnWakeMessageReportsEnvelopeWithoutHandlers) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  size_t report_count = 0;
  TransportSessionImpl session(
      "test_session", channel.GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](std::string_view,
              const browser_actuator::ActuatorDownstreamMessage&) {
            ++report_count;
          }));

  // No handler is registered for the payload, but the wake-up is still
  // reported.
  session.OnWakeMessage(PayloadType::kActuation, kTestPayload);
  EXPECT_EQ(report_count, 1u);
}

TEST(TransportSessionImplTest, OnWakeMessageStopsIfObserverDestroysSession) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  std::unique_ptr<TransportSessionImpl> session;
  session = std::make_unique<TransportSessionImpl>(
      "test_session", channel.GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](std::string_view,
              const browser_actuator::ActuatorDownstreamMessage&) {
            session.reset();
          }));

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);
  EXPECT_CALL(factory, OnNewSession).Times(0);

  session->OnWakeMessage(PayloadType::kControl, kTestPayload);
  EXPECT_EQ(session, nullptr);
}

TEST(TransportSessionImplTest, OnWakeMessageReportsUnspecifiedPayloadType) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  std::vector<browser_actuator::ActuatorDownstreamMessage> reported;
  TransportSessionImpl session(
      "test_session", channel.GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](std::string_view,
              const browser_actuator::ActuatorDownstreamMessage& message) {
            reported.push_back(message);
          }));

  session.OnWakeMessage(PayloadType::kUnspecified, kTestPayload);

  ASSERT_EQ(reported.size(), 1u);
  ASSERT_EQ(reported[0].typed_payloads_size(), 1);
  EXPECT_EQ(reported[0].typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_UNSPECIFIED);
  EXPECT_TRUE(reported[0].typed_payloads(0).proto_payload().type_url().empty());
  EXPECT_EQ(reported[0].typed_payloads(0).proto_payload().value(),
            kTestPayload);
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageStopsIfObserverDestroysSession) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  std::unique_ptr<TransportSessionImpl> session;
  session = std::make_unique<TransportSessionImpl>(
      "test_session", channel.GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](std::string_view,
              const browser_actuator::ActuatorDownstreamMessage&) {
            session.reset();
          }));

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);
  EXPECT_CALL(factory, OnNewSession).Times(0);

  EXPECT_OK(session->ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), kTestPayload,
      /*sequence_number=*/1)));
  EXPECT_EQ(session, nullptr);
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageReportsDeliveredEnvelopesInOrder) {
  MockTransportChannel channel;
  std::vector<int64_t> reported_sequence_numbers;
  TransportSessionImpl session(
      "test_session", channel.GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](std::string_view,
              const browser_actuator::ActuatorDownstreamMessage& message) {
            reported_sequence_numbers.push_back(message.sequence_number());
          }));

  // Sequence 2 arrives first and waits in the reorder buffer, so it is not
  // reported yet.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(2)));
  EXPECT_TRUE(reported_sequence_numbers.empty());

  // Sequence 1 fills the gap; both are reported in delivery order.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(1)));
  EXPECT_THAT(reported_sequence_numbers, testing::ElementsAre(1, 2));

  // Duplicates are dropped by the sequencer and not reported again.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(1)));
  EXPECT_THAT(reported_sequence_numbers, testing::ElementsAre(1, 2));
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageReportsEnvelopeBeforeDispatch) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  std::vector<browser_actuator::ActuatorDownstreamMessage> reported;
  TransportSessionImpl session(
      "test_session", channel.GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](std::string_view,
              const browser_actuator::ActuatorDownstreamMessage& message) {
            reported.push_back(message);
          }));

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);
  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();
  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));
  EXPECT_CALL(*handler_ptr, OnMessage(PayloadType::kControl, kTestPayload))
      .WillOnce([&](PayloadType, std::string_view) {
        EXPECT_EQ(reported.size(), 1u);
      });

  browser_actuator::ActuatorDownstreamMessage message = MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), kTestPayload,
      /*sequence_number=*/1);
  EXPECT_OK(session.ProcessDownstreamMessage(message));

  // The envelope is reported as received, not rebuilt per payload.
  ASSERT_EQ(reported.size(), 1u);
  EXPECT_EQ(reported[0].SerializeAsString(), message.SerializeAsString());
}

TEST(TransportSessionImplTest, StartTimeReturnsCreationTimestamp) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  MockTransportChannel channel;
  base::TimeTicks expected_time = base::TimeTicks::Now();
  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  EXPECT_EQ(session.start_time(), expected_time);
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageBuffersOutOfOrderAndDrainsInSequence) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kExperimentalTriggering});
  registry.RegisterFactory(&factory);

  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();

  std::vector<std::pair<std::string, int64_t>> delivered;
  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));
  EXPECT_CALL(*handler_ptr,
              OnMessage(PayloadType::kExperimentalTriggering, testing::_))
      .WillRepeatedly([&](PayloadType, std::string_view payload) {
        delivered.emplace_back(std::string(payload),
                               session.last_seen_sequence_number());
      });

  // Sequence 3 and 2 arrive before 1 and must be buffered without advancing
  // `last_seen_sequence_number()`.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "payload-3",
      /*sequence_number=*/3)));
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "payload-2",
      /*sequence_number=*/2)));
  EXPECT_TRUE(delivered.empty());
  EXPECT_EQ(session.last_seen_sequence_number(), -1);

  // Sequence 1 fills the gap and drains 1, 2, 3 in ascending order, advancing
  // `last_seen_sequence_number()` before each message's handlers run.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "payload-1",
      /*sequence_number=*/1)));

  EXPECT_THAT(delivered, testing::ElementsAre(
                             std::pair<std::string, int64_t>("payload-1", 1),
                             std::pair<std::string, int64_t>("payload-2", 2),
                             std::pair<std::string, int64_t>("payload-3", 3)));
  EXPECT_EQ(session.last_seen_sequence_number(), 3);
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageFlushesBufferOnTerminatingControlCommand) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory control_factory({PayloadType::kControl},
                                              FactoryId::kControl);
  MockTransportHandlerFactory triggering_factory(
      {PayloadType::kExperimentalTriggering},
      FactoryId::kExperimentalTriggering);
  registry.RegisterFactory(&control_factory);
  registry.RegisterFactory(&triggering_factory);

  auto control_handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* control_handler_ptr = control_handler.get();
  auto triggering_handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* triggering_handler_ptr = triggering_handler.get();

  std::vector<int64_t> delivered_sequences;
  EXPECT_CALL(control_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(control_handler)));
  EXPECT_CALL(triggering_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(triggering_handler)));
  EXPECT_CALL(*control_handler_ptr,
              OnMessage(PayloadType::kControl, testing::_))
      .WillRepeatedly([&](PayloadType, std::string_view) {
        delivered_sequences.push_back(session.last_seen_sequence_number());
      });
  EXPECT_CALL(*triggering_handler_ptr,
              OnMessage(PayloadType::kExperimentalTriggering, testing::_))
      .WillRepeatedly([&](PayloadType, std::string_view) {
        delivered_sequences.push_back(session.last_seen_sequence_number());
      });

  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  std::string serialized_start = start_cmd.SerializeAsString();

  browser_actuator::ControlCommand close_cmd;
  close_cmd.mutable_close_session();
  std::string serialized_close = close_cmd.SerializeAsString();

  // Deliver sequence 1 in-order so `last_seen_sequence_number()` is 1.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), serialized_start,
      /*sequence_number=*/1)));
  EXPECT_THAT(delivered_sequences, testing::ElementsAre(1));

  // Buffer sequences 3 and 5 behind missing sequence 2. Neither a
  // non-terminating ControlCommand (StartSession at sequence 6) nor a duplicate
  // terminating ControlCommand (CloseSession at sequence 1) may flush them.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "buffered-3",
      /*sequence_number=*/3)));
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "buffered-5",
      /*sequence_number=*/5)));
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), serialized_start,
      /*sequence_number=*/6)));
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), serialized_close,
      /*sequence_number=*/1)));
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), serialized_close,
      /*sequence_number=*/0)));
  EXPECT_THAT(delivered_sequences, testing::ElementsAre(1));

  // Terminating CloseSession at sequence 4 (inside the gap below buffered 5 &
  // 6) flushes the buffer and dispatches [3, 4, 5, 6] in ascending order.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), serialized_close,
      /*sequence_number=*/4)));
  EXPECT_THAT(delivered_sequences, testing::ElementsAre(1, 3, 4, 5, 6));
  EXPECT_EQ(session.last_seen_sequence_number(), 6);
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageFlushesFullBufferOnTerminatingControlCommand) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory control_factory({PayloadType::kControl},
                                              FactoryId::kControl);
  MockTransportHandlerFactory triggering_factory(
      {PayloadType::kExperimentalTriggering},
      FactoryId::kExperimentalTriggering);
  registry.RegisterFactory(&control_factory);
  registry.RegisterFactory(&triggering_factory);

  auto control_handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* control_handler_ptr = control_handler.get();
  auto triggering_handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* triggering_handler_ptr = triggering_handler.get();

  std::vector<int64_t> delivered_sequences;
  EXPECT_CALL(control_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(control_handler)));
  EXPECT_CALL(triggering_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(triggering_handler)));
  EXPECT_CALL(*control_handler_ptr,
              OnMessage(PayloadType::kControl, testing::_))
      .WillRepeatedly([&](PayloadType, std::string_view) {
        delivered_sequences.push_back(session.last_seen_sequence_number());
      });
  EXPECT_CALL(*triggering_handler_ptr,
              OnMessage(PayloadType::kExperimentalTriggering, testing::_))
      .WillRepeatedly([&](PayloadType, std::string_view) {
        delivered_sequences.push_back(session.last_seen_sequence_number());
      });

  // Fill the reorder buffer to `kDefaultMaxBufferedMessages` behind missing
  // sequence 1.
  std::vector<int64_t> expected_sequences;
  for (size_t i = 0;
       i < DownstreamMessageSequencer::kDefaultMaxBufferedMessages; ++i) {
    const int64_t seq = static_cast<int64_t>(i + 2);
    expected_sequences.push_back(seq);
    EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
        browser_actuator::
            ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
        ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "buffered",
        seq)));
  }
  EXPECT_TRUE(delivered_sequences.empty());

  // A terminating CloseSession command arriving when the buffer is already
  // full bypasses the capacity check, drains the full buffer, and completes.
  browser_actuator::ControlCommand close_cmd;
  close_cmd.mutable_close_session();
  const int64_t close_seq = static_cast<int64_t>(
      DownstreamMessageSequencer::kDefaultMaxBufferedMessages + 2);
  expected_sequences.push_back(close_seq);
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), close_cmd.SerializeAsString(),
      close_seq)));

  EXPECT_EQ(delivered_sequences, expected_sequences);
  EXPECT_EQ(session.last_seen_sequence_number(), close_seq);

  // Because `sequencer_.AdvanceLastSeenTo(close_seq)` updated the sequencer
  // cursor on `CloseChannel`/`CloseSession` bypass, re-delivering the same or
  // lower sequence number must be dropped as a duplicate rather than
  // re-dispatching the terminating command.
  browser_actuator::ControlCommand close_channel_cmd;
  close_channel_cmd.mutable_close_channel();
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl),
      close_channel_cmd.SerializeAsString(), close_seq)));
  EXPECT_EQ(delivered_sequences, expected_sequences);

  // A subsequent normal payload at `close_seq + 1` (e.g. on a reconnected
  // stream after `kCloseChannel`) must be dispatched immediately rather than
  // buffered behind a phantom gap at `close_seq`.
  const int64_t next_seq = close_seq + 1;
  expected_sequences.push_back(next_seq);
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "post-close",
      next_seq)));
  EXPECT_EQ(delivered_sequences, expected_sequences);
  EXPECT_EQ(session.last_seen_sequence_number(), next_seq);
}

TEST(TransportSessionImplTest,
     RejectsTerminatingControlCommandWithInt64MaxSequenceNumber) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  browser_actuator::ControlCommand close_cmd;
  close_cmd.mutable_close_channel();
  EXPECT_THAT(
      session.ProcessDownstreamMessage(MakeDownstreamMessage(
          browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
          ExpectedTypeUrl(PayloadType::kControl), close_cmd.SerializeAsString(),
          std::numeric_limits<int64_t>::max())),
      base::test::ErrorIs(
          DownstreamMessageSequencer::Error::kInvalidSequenceNumber));
  EXPECT_EQ(session.consecutive_invalid_sequence_numbers(), 1u);
}

TEST(TransportSessionImplTest,
     TerminatingControlCommandWithInvalidTypeUrlDoesNotFlushBuffer) {
  base::HistogramTester histogram_tester;
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory control_factory({PayloadType::kControl},
                                              FactoryId::kControl);
  MockTransportHandlerFactory triggering_factory(
      {PayloadType::kExperimentalTriggering},
      FactoryId::kExperimentalTriggering);
  registry.RegisterFactory(&control_factory);
  registry.RegisterFactory(&triggering_factory);

  auto triggering_handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* triggering_handler_ptr = triggering_handler.get();

  std::vector<int64_t> delivered_sequences;
  EXPECT_CALL(control_factory, OnNewSession).Times(0);
  EXPECT_CALL(triggering_factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(triggering_handler)));
  EXPECT_CALL(*triggering_handler_ptr,
              OnMessage(PayloadType::kExperimentalTriggering, testing::_))
      .WillRepeatedly([&](PayloadType, std::string_view) {
        delivered_sequences.push_back(session.last_seen_sequence_number());
      });

  // Buffer sequence 2 behind missing sequence 1.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "buffered-2",
      /*sequence_number=*/2)));
  EXPECT_TRUE(delivered_sequences.empty());
  EXPECT_EQ(session.last_seen_sequence_number(), -1);

  browser_actuator::ControlCommand close_cmd;
  close_cmd.mutable_close_channel();
  const std::string serialized_close = close_cmd.SerializeAsString();

  // Terminating control commands with an empty or mismatched `type_url` must
  // not satisfy `HasTerminatingControlCommand()`, so they are buffered behind
  // missing sequence 1 rather than prematurely flushing the reorder buffer.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      /*type_url=*/"", serialized_close, /*sequence_number=*/3)));
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), serialized_close,
      /*sequence_number=*/4)));
  EXPECT_TRUE(delivered_sequences.empty());
  EXPECT_EQ(session.last_seen_sequence_number(), -1);

  // Filling the gap at sequence 1 drains [1, 2, 3, 4] in order; sequences 1
  // and 2 are dispatched while sequences 3 and 4 are dropped due to `type_url`
  // mismatch.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "fill-1",
      /*sequence_number=*/1)));
  EXPECT_THAT(delivered_sequences, testing::ElementsAre(1, 2));
  EXPECT_EQ(session.last_seen_sequence_number(), 4);
  histogram_tester.ExpectUniqueSample(
      "StreamTransport.Downstream.PayloadDropped",
      DownstreamPayloadDropReason::kTypeUrlMismatch, 2);
}

TEST(TransportSessionImplTest, HandlerDestroysSessionDuringMultiMessageDrain) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  auto session = std::make_unique<TransportSessionImpl>("test_session",
                                                        channel.GetWeakPtr());
  TransportSessionImpl* session_ptr = session.get();

  MockTransportHandlerFactory factory({PayloadType::kExperimentalTriggering});
  registry.RegisterFactory(&factory);

  int dispatch_count = 0;
  auto handler = std::make_unique<CallbackTransportHandler>(base::BindOnce(
      [](std::unique_ptr<TransportSessionImpl>* s, int* count) {
        ++(*count);
        s->reset();
      },
      &session, &dispatch_count));
  EXPECT_CALL(factory, OnNewSession(session_ptr))
      .WillOnce(testing::Return(std::move(handler)));

  // Buffer sequence 2 behind missing sequence 1, then deliver sequence 1 so
  // [1, 2] drain in a single batch while message 1's handler destroys
  // `session`.
  EXPECT_OK(session_ptr->ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "msg-2",
      /*sequence_number=*/2)));
  EXPECT_OK(session_ptr->ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::
          ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_EXPERIMENTAL_TRIGGERING,
      ExpectedTypeUrl(PayloadType::kExperimentalTriggering), "msg-1",
      /*sequence_number=*/1)));
  EXPECT_EQ(dispatch_count, 1);
  EXPECT_EQ(session, nullptr);
}

TEST(TransportSessionImplTest,
     ProcessDownstreamMessageReturnsBufferFullOnOverflow) {
  MockTransportChannel channel;
  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  for (size_t i = 0;
       i < DownstreamMessageSequencer::kDefaultMaxBufferedMessages; ++i) {
    EXPECT_OK(session.ProcessDownstreamMessage(
        MakeSequenceOnlyMessage(static_cast<int64_t>(i + 2))));
  }

  EXPECT_THAT(
      session.ProcessDownstreamMessage(
          MakeSequenceOnlyMessage(static_cast<int64_t>(
              DownstreamMessageSequencer::kDefaultMaxBufferedMessages + 2))),
      base::test::ErrorIs(DownstreamMessageSequencer::Error::kBufferFull));
  EXPECT_EQ(session.last_seen_sequence_number(), -1);
}

TEST(TransportSessionImplTest,
     TracksAndResetsConsecutiveInvalidSequenceNumbers) {
  MockTransportChannel channel;
  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  EXPECT_EQ(session.consecutive_invalid_sequence_numbers(), 0u);

  EXPECT_THAT(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(-1)),
              base::test::ErrorIs(
                  DownstreamMessageSequencer::Error::kInvalidSequenceNumber));
  EXPECT_EQ(session.consecutive_invalid_sequence_numbers(), 1u);

  EXPECT_THAT(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(-2)),
              base::test::ErrorIs(
                  DownstreamMessageSequencer::Error::kInvalidSequenceNumber));
  EXPECT_EQ(session.consecutive_invalid_sequence_numbers(), 2u);

  // An out-of-band wake message (sequence 0) resets the consecutive counter.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(0)));
  EXPECT_EQ(session.consecutive_invalid_sequence_numbers(), 0u);

  EXPECT_THAT(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(-1)),
              base::test::ErrorIs(
                  DownstreamMessageSequencer::Error::kInvalidSequenceNumber));
  EXPECT_EQ(session.consecutive_invalid_sequence_numbers(), 1u);

  // A message with a valid stream sequence number also resets the counter.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(1)));
  EXPECT_EQ(session.consecutive_invalid_sequence_numbers(), 0u);
}

TEST(TransportSessionImplTest, TracksAndResetsConsecutiveBufferFullErrors) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());
  EXPECT_EQ(session.consecutive_buffer_full_errors(), 0u);

  // Fill the reorder buffer behind missing sequence 1.
  for (size_t i = 0;
       i < DownstreamMessageSequencer::kDefaultMaxBufferedMessages; ++i) {
    EXPECT_OK(session.ProcessDownstreamMessage(
        MakeSequenceOnlyMessage(static_cast<int64_t>(i + 2))));
  }
  EXPECT_EQ(session.consecutive_buffer_full_errors(), 0u);

  const int64_t first_overflow_seq = static_cast<int64_t>(
      DownstreamMessageSequencer::kDefaultMaxBufferedMessages + 2);
  EXPECT_THAT(
      session.ProcessDownstreamMessage(
          MakeSequenceOnlyMessage(first_overflow_seq)),
      base::test::ErrorIs(DownstreamMessageSequencer::Error::kBufferFull));
  EXPECT_EQ(session.consecutive_buffer_full_errors(), 1u);

  EXPECT_THAT(
      session.ProcessDownstreamMessage(
          MakeSequenceOnlyMessage(first_overflow_seq + 1)),
      base::test::ErrorIs(DownstreamMessageSequencer::Error::kBufferFull));
  EXPECT_EQ(session.consecutive_buffer_full_errors(), 2u);

  // A duplicate of an already-buffered message does not drain the gap and must
  // not reset the consecutive buffer-full counter.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(2)));
  EXPECT_EQ(session.consecutive_buffer_full_errors(), 2u);

  // Delivering missing sequence 1 drains the buffer and resets the counter.
  EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(1)));
  EXPECT_EQ(session.consecutive_buffer_full_errors(), 0u);

  // Fill the reorder buffer again behind missing `first_overflow_seq` and
  // trigger another overflow.
  for (size_t i = 0;
       i < DownstreamMessageSequencer::kDefaultMaxBufferedMessages; ++i) {
    EXPECT_OK(session.ProcessDownstreamMessage(MakeSequenceOnlyMessage(
        first_overflow_seq + 1 + static_cast<int64_t>(i))));
  }
  const int64_t second_overflow_seq =
      first_overflow_seq + 1 +
      static_cast<int64_t>(
          DownstreamMessageSequencer::kDefaultMaxBufferedMessages);
  EXPECT_THAT(
      session.ProcessDownstreamMessage(
          MakeSequenceOnlyMessage(second_overflow_seq)),
      base::test::ErrorIs(DownstreamMessageSequencer::Error::kBufferFull));
  EXPECT_EQ(session.consecutive_buffer_full_errors(), 1u);

  // A terminating `ControlCommand` flushes the buffer and resets the counter.
  browser_actuator::ControlCommand close_cmd;
  close_cmd.mutable_close_session();
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), close_cmd.SerializeAsString(),
      second_overflow_seq + 1)));
  EXPECT_EQ(session.consecutive_buffer_full_errors(), 0u);
}

TEST(TransportSessionImplTest,
     UnregisterFactoryDestroysHandlerAndStopsRouting) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory1({PayloadType::kUnspecified},
                                       kTestFactoryId1);
  MockTransportHandlerFactory factory2({PayloadType::kUnspecified},
                                       kTestFactoryId2);
  registry.RegisterFactory(&factory1);
  registry.RegisterFactory(&factory2);

  auto handler1 = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr1 = handler1.get();
  auto handler2 = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr2 = handler2.get();

  EXPECT_CALL(factory1, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler1)));
  EXPECT_CALL(factory2, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler2)));

  EXPECT_CALL(*handler_ptr1, OnMessage(PayloadType::kUnspecified, kTestPayload))
      .Times(1);
  EXPECT_CALL(*handler_ptr2, OnMessage(PayloadType::kUnspecified, kTestPayload))
      .Times(2);

  EXPECT_TRUE(session.ProcessPayload(PayloadType::kUnspecified, kTestPayload)
                  .has_value());

  registry.UnregisterFactory(&factory1);

  EXPECT_TRUE(session.ProcessPayload(PayloadType::kUnspecified, kTestPayload)
                  .has_value());
}

TEST(TransportSessionImplTest,
     RegistryDestroyedBeforeSessionResetsObservation) {
  MockTransportChannel channel;
  auto registry = std::make_unique<TransportHandlerFactoryRegistryImpl>();

  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(registry.get()));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());

  MockTransportHandlerFactory factory({PayloadType::kUnspecified},
                                      kTestFactoryId1);
  registry->RegisterFactory(&factory);

  auto handler = std::make_unique<MockTransportHandler>();
  EXPECT_CALL(*handler, OnMessage(PayloadType::kUnspecified, kTestPayload))
      .Times(1);
  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));

  EXPECT_TRUE(session.ProcessPayload(PayloadType::kUnspecified, kTestPayload)
                  .has_value());

  registry.reset();
}

TEST(TransportSessionImplTest, CloseSendsCloseSessionAndDestroysSession) {
  MockTransportChannel channel;
  TransportSessionRegistryImpl session_registry(channel.GetWeakPtr());
  EXPECT_CALL(channel, GetSessionRegistry())
      .WillRepeatedly(testing::Return(&session_registry));

  TransportSession* session =
      session_registry.CreateSession("s1", InitIngressSource::kUnspecified);
  ASSERT_NE(session, nullptr);
  EXPECT_NE(session_registry.GetSession("s1"), nullptr);

  EXPECT_CALL(channel,
              SendUpstreamMessage(std::string_view("s1"), PayloadType::kControl,
                                  testing::_, std::optional<int64_t>()))
      .WillOnce([&](std::string_view, PayloadType,
                    const google::protobuf::MessageLite& msg,
                    std::optional<int64_t>) {
        // Session must still exist in the registry when SendUpstreamMessage
        // runs so TransportChannelImpl::SendUpstreamMessage can look it up.
        EXPECT_NE(session_registry.GetSession("s1"), nullptr);
        const auto& cmd =
            static_cast<const browser_actuator::ControlCommand&>(msg);
        EXPECT_TRUE(cmd.has_close_session());
      });

  session->Close();
  EXPECT_EQ(session_registry.GetSession("s1"), nullptr);
}

TEST(TransportSessionImplTest, CreateSeedsSequenceNumberByIngressSource) {
  MockTransportChannel channel;

  std::unique_ptr<TransportSessionImpl> local_session =
      TransportSessionImpl::Create("s_local", channel.GetWeakPtr(),
                                   InitIngressSource::kLocalChromeIngest);
  ASSERT_NE(local_session, nullptr);
  EXPECT_EQ(local_session->client_sequence_number(), 1);

  std::unique_ptr<TransportSessionImpl> fcm_session =
      TransportSessionImpl::Create("s_fcm", channel.GetWeakPtr(),
                                   InitIngressSource::kFcmPush);
  ASSERT_NE(fcm_session, nullptr);
  EXPECT_EQ(fcm_session->client_sequence_number(), 0);

  std::unique_ptr<TransportSessionImpl> stream_session =
      TransportSessionImpl::Create("s_stream", channel.GetWeakPtr(),
                                   InitIngressSource::kWatchSessionsStream);
  ASSERT_NE(stream_session, nullptr);
  EXPECT_EQ(stream_session->client_sequence_number(), 0);

  std::unique_ptr<TransportSessionImpl> unspecified_session =
      TransportSessionImpl::Create("s_unspecified", channel.GetWeakPtr(),
                                   InitIngressSource::kUnspecified);
  ASSERT_NE(unspecified_session, nullptr);
  EXPECT_EQ(unspecified_session->client_sequence_number(), 0);
}

browser_actuator::ActuatorUpstreamMessage MakeUpstreamEnvelope(
    std::string_view session_id,
    int64_t seq,
    std::string_view payload = "payload") {
  browser_actuator::ActuatorUpstreamMessage msg;
  msg.set_session_id(std::string(session_id));
  msg.set_client_sequence_number(seq);
  browser_actuator::ActuatorUpstreamTypedPayload* typed =
      msg.add_typed_payloads();
  typed->set_payload_type(
      browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_PROBE);
  typed->mutable_proto_payload()->set_value(std::string(payload));
  return msg;
}

struct DispatchedResend {
  browser_actuator::ActuatorUpstreamMessage envelope;
  base::OnceCallback<void(int)> callback;
};

struct ResendSessionHarness {
  explicit ResendSessionHarness(bool auto_complete_200 = false) {
    session = std::make_unique<TransportSessionImpl>(
        "s1", channel.GetWeakPtr(),
        TransportSessionImpl::DownstreamMessageCallback(),
        base::BindLambdaForTesting(
            [this, auto_complete_200](
                const browser_actuator::ActuatorUpstreamMessage& envelope,
                base::OnceCallback<void(int)> cb) {
              if (auto_complete_200) {
                dispatched.push_back({envelope, {}});
                std::move(cb).Run(200);
              } else {
                dispatched.push_back({envelope, std::move(cb)});
              }
            }));
  }

  void SendSeqs(int64_t from, int64_t to, bool buffer = true) {
    for (int64_t seq = from; seq <= to; ++seq) {
      session->IncrementClientSequenceNumber();
      if (buffer) {
        session->BufferUpstreamMessage(MakeUpstreamEnvelope("s1", seq));
      }
    }
  }

  MockTransportChannel channel;
  std::vector<DispatchedResend> dispatched;
  std::unique_ptr<TransportSessionImpl> session;
};

void ExpectProbeResend(
    const browser_actuator::ActuatorUpstreamMessage& envelope,
    int64_t expected_seq,
    int32_t expected_attempt,
    std::optional<std::string_view> expected_payload = std::nullopt) {
  EXPECT_EQ(envelope.client_sequence_number(), expected_seq);
  EXPECT_EQ(envelope.resend_attempt(), expected_attempt);
  ASSERT_EQ(envelope.typed_payloads_size(), 1);
  EXPECT_EQ(envelope.typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_PROBE);
  if (expected_payload.has_value()) {
    EXPECT_EQ(envelope.typed_payloads(0).proto_payload().value(),
              *expected_payload);
  }
}

void ExpectUnavailableTombstone(
    const browser_actuator::ActuatorUpstreamMessage& envelope,
    int64_t expected_seq,
    int32_t expected_attempt,
    browser_actuator::ControlCommand::UpstreamUnavailable::Reason
        expected_reason) {
  EXPECT_EQ(envelope.client_sequence_number(), expected_seq);
  EXPECT_EQ(envelope.resend_attempt(), expected_attempt);
  ASSERT_EQ(envelope.typed_payloads_size(), 1);
  EXPECT_EQ(envelope.typed_payloads(0).payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  EXPECT_EQ(envelope.typed_payloads(0).proto_payload().type_url(),
            ExpectedTypeUrl(PayloadType::kControl));
  browser_actuator::ControlCommand cmd;
  ASSERT_TRUE(
      cmd.ParseFromString(envelope.typed_payloads(0).proto_payload().value()));
  ASSERT_TRUE(cmd.has_upstream_unavailable());
  EXPECT_EQ(cmd.upstream_unavailable().reason(), expected_reason);
}

TEST(TransportSessionImplTest,
     HandleResendUpstreamDispatchesResendsAndTombstonesInOrder) {
  using UnavailableReason =
      browser_actuator::ControlCommand::UpstreamUnavailable;
  base::HistogramTester histograms;
  ResendSessionHarness h;

  // Advance sequence cursor to 5, buffering only 2, 4, 5 (1 and 3 missing).
  h.SendSeqs(1, 5, /*buffer=*/false);
  h.session->BufferUpstreamMessage(MakeUpstreamEnvelope("s1", 2, "p2"));
  h.session->BufferUpstreamMessage(MakeUpstreamEnvelope("s1", 4, "p4"));
  h.session->BufferUpstreamMessage(MakeUpstreamEnvelope("s1", 5, "p5"));

  // Non-positive and out-of-range `from_sequence_number` values are ignored.
  for (int64_t bad_from : {0, -2, 6}) {
    h.session->HandleResendUpstream(bad_from);
  }
  EXPECT_TRUE(h.dispatched.empty());

  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  ASSERT_EQ(h.dispatched.size(), 5u);
  for (const auto& item : h.dispatched) {
    EXPECT_EQ(item.envelope.session_id(), "s1");
  }
  ExpectUnavailableTombstone(h.dispatched[0].envelope, 1, 1,
                             UnavailableReason::REASON_NOT_BUFFERED);
  ExpectProbeResend(h.dispatched[1].envelope, 2, 1, "p2");
  ExpectUnavailableTombstone(h.dispatched[2].envelope, 3, 1,
                             UnavailableReason::REASON_NOT_BUFFERED);
  ExpectProbeResend(h.dispatched[3].envelope, 4, 1, "p4");
  ExpectProbeResend(h.dispatched[4].envelope, 5, 1, "p5");

  // Complete all 5 and re-request from seq 2: attempts increment to 2.
  for (auto& item : h.dispatched) {
    std::move(item.callback).Run(200);
  }
  h.dispatched.clear();

  h.session->HandleResendUpstream(/*from_sequence_number=*/2);
  ASSERT_EQ(h.dispatched.size(), 4u);
  ExpectProbeResend(h.dispatched[0].envelope, 2, 2);
  ExpectUnavailableTombstone(h.dispatched[1].envelope, 3, 2,
                             UnavailableReason::REASON_NOT_BUFFERED);
  ExpectProbeResend(h.dispatched[2].envelope, 4, 2);
  ExpectProbeResend(h.dispatched[3].envelope, 5, 2);

  histograms.ExpectBucketCount("StreamTransport.UpstreamReplay.DispatchedItem",
                               UpstreamReplayItemType::kResend, 6);
  histograms.ExpectBucketCount("StreamTransport.UpstreamReplay.DispatchedItem",
                               UpstreamReplayItemType::kTombstone, 3);
  histograms.ExpectUniqueSample(
      "StreamTransport.UpstreamReplay.TombstoneReason",
      UpstreamReplayTombstoneReason::kNotBuffered, 3);
  histograms.ExpectUniqueSample(
      "StreamTransport.UpstreamReplay.ResendHttpStatus", 200, 5);
}

TEST(TransportSessionImplTest,
     HandleResendUpstreamEnforcesInFlightLimitAndMergesSecondRequest) {
  ResendSessionHarness h;
  h.SendSeqs(1, 11);

  // 1..11: 8 in flight, 3 queued (9..11).
  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  EXPECT_EQ(h.dispatched.size(), TransportSessionImpl::kMaxInFlightResends);
  EXPECT_EQ(h.session->in_flight_resends_for_testing(), 8u);
  EXPECT_EQ(h.session->queued_resends_for_testing(), 3u);

  // Send 12..13 and request from 5: 5..11 deduplicated, 12..13 merged.
  h.SendSeqs(12, 13);
  h.session->HandleResendUpstream(/*from_sequence_number=*/5);
  EXPECT_EQ(h.dispatched.size(), 8u);
  EXPECT_EQ(h.session->in_flight_resends_for_testing(), 8u);
  EXPECT_EQ(h.session->queued_resends_for_testing(), 5u);

  std::vector<int64_t> sent_seqs;
  while (!h.dispatched.empty()) {
    std::vector<DispatchedResend> batch = std::exchange(h.dispatched, {});
    for (DispatchedResend& item : batch) {
      sent_seqs.push_back(item.envelope.client_sequence_number());
      EXPECT_EQ(item.envelope.resend_attempt(), 1);
      std::move(item.callback).Run(200);
    }
  }
  EXPECT_EQ(h.session->in_flight_resends_for_testing(), 0u);
  EXPECT_EQ(h.session->queued_resends_for_testing(), 0u);
  EXPECT_THAT(sent_seqs,
              testing::ElementsAre(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13));
}

TEST(TransportSessionImplTest,
     HandleResendUpstreamSafeWhenSessionDestroyedMidDrain) {
  ResendSessionHarness h;
  h.SendSeqs(1, 10);

  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  ASSERT_EQ(h.dispatched.size(), 8u);

  // Destroy the session while 8 resends are in flight and 2 remain queued.
  h.session.reset();
  for (auto& item : h.dispatched) {
    std::move(item.callback).Run(200);
  }
  EXPECT_EQ(h.dispatched.size(), 8u);
}

TEST(TransportSessionImplTest,
     HandleResendUpstreamSendsTombstonesWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kBrowserActuatorUpstreamReplay);
  base::HistogramTester histograms;
  ResendSessionHarness h(/*auto_complete_200=*/true);

  h.SendSeqs(1, 3);
  EXPECT_EQ(h.session->replay_buffer_for_testing().GetStats().buffered_entries,
            0u);

  // Out-of-bounds `from_sequence_number` values are ignored when disabled too.
  h.session->HandleResendUpstream(/*from_sequence_number=*/0);
  h.session->HandleResendUpstream(/*from_sequence_number=*/4);
  EXPECT_TRUE(h.dispatched.empty());

  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  ASSERT_EQ(h.dispatched.size(), 3u);
  for (size_t i = 0; i < 3; ++i) {
    ExpectUnavailableTombstone(
        h.dispatched[i].envelope,
        /*expected_seq=*/base::checked_cast<int64_t>(i) + 1,
        /*expected_attempt=*/1,
        browser_actuator::ControlCommand::UpstreamUnavailable::
            REASON_REPLAY_DISABLED);
  }
  histograms.ExpectUniqueSample(
      "StreamTransport.UpstreamReplay.TombstoneReason",
      UpstreamReplayTombstoneReason::kReplayDisabled, 3);
}

TEST(TransportSessionImplTest, HandleResendUpstreamClassifiesTombstoneReasons) {
  using UnavailableReason =
      browser_actuator::ControlCommand::UpstreamUnavailable;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kBrowserActuatorUpstreamReplay,
        {{kUpstreamReplayBufferMaxEntries.name, "2"},
         {kUpstreamReplayBufferMaxBytes.name, "64"}}}},
      {});
  base::HistogramTester histograms;
  ResendSessionHarness h(/*auto_complete_200=*/true);

  // Seq 1 evicted by count cap, seq 2 oversized, 3..4 buffered, 5 never
  // buffered.
  h.SendSeqs(1, 5, /*buffer=*/false);
  h.session->BufferUpstreamMessage(MakeUpstreamEnvelope("s1", 1, "p1"));
  h.session->BufferUpstreamMessage(
      MakeUpstreamEnvelope("s1", 2, std::string(128, 'x')));
  h.session->BufferUpstreamMessage(MakeUpstreamEnvelope("s1", 3, "p3"));
  h.session->BufferUpstreamMessage(MakeUpstreamEnvelope("s1", 4, "p4"));

  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  ASSERT_EQ(h.dispatched.size(), 5u);
  ExpectUnavailableTombstone(h.dispatched[0].envelope, 1, 1,
                             UnavailableReason::REASON_EVICTED);
  ExpectUnavailableTombstone(h.dispatched[1].envelope, 2, 1,
                             UnavailableReason::REASON_OVERSIZED);
  ExpectProbeResend(h.dispatched[2].envelope, 3, 1);
  ExpectProbeResend(h.dispatched[3].envelope, 4, 1);
  ExpectUnavailableTombstone(h.dispatched[4].envelope, 5, 1,
                             UnavailableReason::REASON_NOT_BUFFERED);

  histograms.ExpectBucketCount("StreamTransport.UpstreamReplay.TombstoneReason",
                               UpstreamReplayTombstoneReason::kEvicted, 1);
  histograms.ExpectBucketCount("StreamTransport.UpstreamReplay.TombstoneReason",
                               UpstreamReplayTombstoneReason::kOversized, 1);
  histograms.ExpectBucketCount("StreamTransport.UpstreamReplay.TombstoneReason",
                               UpstreamReplayTombstoneReason::kNotBuffered, 1);
}

TEST(TransportSessionImplTest,
     HandleResendUpstreamRecordsQueueTruncationHistogram) {
  base::HistogramTester histograms;
  ResendSessionHarness h;
  h.SendSeqs(1, 10, /*buffer=*/false);

  // First request within caps: recorded as not truncated (`false`).
  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  histograms.ExpectBucketCount(
      "StreamTransport.UpstreamReplay.ResendQueueTruncated", false, 1);

  // Second request pushing the pending queue past `kMaxQueuedResends`:
  // truncated.
  const int64_t total_sent =
      base::checked_cast<int64_t>(TransportSessionImpl::kMaxQueuedResends) + 20;
  h.SendSeqs(11, total_sent, /*buffer=*/false);
  h.session->HandleResendUpstream(/*from_sequence_number=*/11);
  EXPECT_EQ(h.session->in_flight_resends_for_testing(),
            TransportSessionImpl::kMaxInFlightResends);
  EXPECT_EQ(h.session->queued_resends_for_testing(),
            TransportSessionImpl::kMaxQueuedResends);
  histograms.ExpectBucketCount(
      "StreamTransport.UpstreamReplay.ResendQueueTruncated", true, 1);
}

TEST(TransportSessionImplTest,
     HandleResendUpstreamRecordsErrorMetricsAndContinuesDrainWithoutRetry) {
  base::HistogramTester histograms;
  ResendSessionHarness h;
  h.SendSeqs(1, 10);

  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  ASSERT_EQ(h.dispatched.size(), 8u);

  // Fail seq 1 with HTTP 500 and seq 2 with local error -1: neither retries
  // automatically, and queued seqs 9..10 drain immediately.
  std::move(h.dispatched[0].callback).Run(500);
  std::move(h.dispatched[1].callback).Run(-1);
  ASSERT_EQ(h.dispatched.size(), 10u);
  EXPECT_EQ(h.dispatched[8].envelope.client_sequence_number(), 9);
  EXPECT_EQ(h.dispatched[9].envelope.client_sequence_number(), 10);

  // HTTP 500 is recorded; local error (-1) has no HTTP status and is omitted.
  histograms.ExpectUniqueSample(
      "StreamTransport.UpstreamReplay.ResendHttpStatus", 500, 1);
}

TEST(TransportSessionImplTest,
     DrainResendQueueSafeWhenSessionDestroyedSynchronouslyInCallback) {
  MockTransportChannel channel;
  size_t dispatch_count = 0;

  std::unique_ptr<TransportSessionImpl> session;
  session = std::make_unique<TransportSessionImpl>(
      "s1", channel.GetWeakPtr(),
      TransportSessionImpl::DownstreamMessageCallback(),
      base::BindLambdaForTesting(
          [&](const browser_actuator::ActuatorUpstreamMessage&,
              base::OnceCallback<void(int)>) {
            if (++dispatch_count == 2) {
              session.reset();
            }
          }));

  for (int i = 1; i <= 5; ++i) {
    session->IncrementClientSequenceNumber();
    session->BufferUpstreamMessage(MakeUpstreamEnvelope("s1", i));
  }

  session->HandleResendUpstream(/*from_sequence_number=*/1);
  EXPECT_EQ(session, nullptr);
  EXPECT_EQ(dispatch_count, 2u);
}

TEST(TransportSessionImplTest,
     HandleResendUpstreamTruncatesDisabledFeatureWindowAtLookupCap) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kBrowserActuatorUpstreamReplay);
  base::HistogramTester histograms;
  ResendSessionHarness h;

  const int64_t total_sent = base::checked_cast<int64_t>(
                                 UpstreamReplayBuffer::kMaxSequencesPerLookup) +
                             10;
  h.SendSeqs(1, total_sent, /*buffer=*/false);

  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  EXPECT_EQ(h.session->in_flight_resends_for_testing(),
            TransportSessionImpl::kMaxInFlightResends);
  EXPECT_EQ(h.session->queued_resends_for_testing(),
            UpstreamReplayBuffer::kMaxSequencesPerLookup -
                TransportSessionImpl::kMaxInFlightResends);
  histograms.ExpectUniqueSample(
      "StreamTransport.UpstreamReplay.ResendQueueTruncated", true, 1);
}

TEST(TransportSessionImplTest, AckUpstreamThroughPrunesBufferAndQueuedResends) {
  ResendSessionHarness h;
  h.SendSeqs(1, 11);

  // Request from 1 covers 1..11: 1..8 in flight, 9..11 queued.
  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  ASSERT_EQ(h.dispatched.size(), 8u);
  ASSERT_EQ(h.session->queued_resends_for_testing(), 3u);

  // Ack through 10 drops 1..10 from buffer and prunes queued 9..10 (plus
  // attempt counters for 1..10), leaving only seq 11 queued.
  h.session->AckUpstreamThrough(10);
  const auto stats = h.session->replay_buffer_for_testing().GetStats();
  EXPECT_EQ(stats.buffered_entries, 1u);
  EXPECT_EQ(stats.oldest_sequence_number, 11);
  EXPECT_EQ(stats.acked_through_sequence_number, 10);
  EXPECT_EQ(h.session->queued_resends_for_testing(), 1u);

  // Completing an in-flight resend (seq 1) drains only seq 11.
  std::move(h.dispatched[0].callback).Run(200);
  ASSERT_EQ(h.dispatched.size(), 9u);
  EXPECT_EQ(h.dispatched[8].envelope.client_sequence_number(), 11);
  EXPECT_EQ(h.dispatched[8].envelope.resend_attempt(), 1);

  // Re-request unacked seq 11 (counter kept -> 2) and acked seq 1 (counter
  // pruned -> restarts at 1).
  std::move(h.dispatched[1].callback).Run(200);
  std::move(h.dispatched[8].callback).Run(200);
  h.session->HandleResendUpstream(/*from_sequence_number=*/11);
  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  ASSERT_EQ(h.dispatched.size(), 11u);
  EXPECT_EQ(h.dispatched[9].envelope.client_sequence_number(), 11);
  EXPECT_EQ(h.dispatched[9].envelope.resend_attempt(), 2);
  EXPECT_EQ(h.dispatched[10].envelope.client_sequence_number(), 1);
  EXPECT_EQ(h.dispatched[10].envelope.resend_attempt(), 1);
}

TEST(TransportSessionImplTest,
     AckUpstreamThroughPrunesQueuedTombstonesWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kBrowserActuatorUpstreamReplay);
  ResendSessionHarness h;
  h.SendSeqs(1, 11, /*buffer=*/false);

  h.session->HandleResendUpstream(/*from_sequence_number=*/1);
  ASSERT_EQ(h.dispatched.size(), 8u);
  ASSERT_EQ(h.session->queued_resends_for_testing(), 3u);

  // Ack through 10 still prunes queued tombstones 9 and 10, leaving only 11.
  h.session->AckUpstreamThrough(10);
  EXPECT_EQ(h.session->queued_resends_for_testing(), 1u);
  EXPECT_EQ(h.session->replay_buffer_for_testing()
                .GetStats()
                .acked_through_sequence_number,
            0);

  std::move(h.dispatched[0].callback).Run(200);
  ASSERT_EQ(h.dispatched.size(), 9u);
  EXPECT_EQ(h.dispatched[8].envelope.client_sequence_number(), 11);
}

TEST(TransportSessionImplTest, AckUpstreamThroughClampsToClientSequenceNumber) {
  ResendSessionHarness h;

  // Before any upstream message is sent, an over-ack clamps to 0.
  h.session->AckUpstreamThrough(50);
  EXPECT_EQ(h.session->replay_buffer_for_testing()
                .GetStats()
                .acked_through_sequence_number,
            0);

  h.SendSeqs(1, 3);
  ASSERT_EQ(h.session->replay_buffer_for_testing().GetStats().buffered_entries,
            3u);

  // An ack beyond `client_sequence_number_` clamps to 3, clears 1..3, and
  // still allows seq 4 to be buffered.
  h.session->AckUpstreamThrough(100);
  auto stats = h.session->replay_buffer_for_testing().GetStats();
  EXPECT_EQ(stats.buffered_entries, 0u);
  EXPECT_EQ(stats.acked_through_sequence_number, 3);

  h.SendSeqs(4, 4);
  stats = h.session->replay_buffer_for_testing().GetStats();
  EXPECT_EQ(stats.buffered_entries, 1u);
  EXPECT_EQ(stats.oldest_sequence_number, 4);
  EXPECT_EQ(stats.newest_sequence_number, 4);
}

// Verifies that repeated OnReconnectWake() calls refresh last_activity_time_,
// report sequence-0 ReconnectSession envelopes to observers, and dispatch to
// control handlers with dispatching_sequence_number() == 0 without changing
// last_seen_sequence_number_.
TEST(TransportSessionImplTest,
     OnReconnectWakeDispatchesRepeatedlyAndPreservesSequence) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  std::vector<browser_actuator::ActuatorDownstreamMessage> reported;
  TransportSessionImpl session(
      "test_session", channel.GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](std::string_view,
              const browser_actuator::ActuatorDownstreamMessage& msg) {
            reported.push_back(msg);
          }));

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);
  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();
  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));

  // Advance past the initial sequence-0 wake and sequence-1 stream message so
  // the reconnect wakes below can be verified against a live cursor of 1.
  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  const std::string serialized_start = start_cmd.SerializeAsString();
  EXPECT_CALL(*handler_ptr, OnMessage(PayloadType::kControl, serialized_start));
  session.OnWakeMessage(PayloadType::kControl, serialized_start);

  EXPECT_CALL(*handler_ptr, OnMessage(PayloadType::kControl, "stream-seq-1"));
  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), "stream-seq-1",
      /*sequence_number=*/1)));
  ASSERT_EQ(session.last_seen_sequence_number(), 1);
  const base::TimeTicks time_before_reconnect = session.last_activity_time();

  browser_actuator::ControlCommand reconnect_cmd;
  reconnect_cmd.mutable_reconnect_session();
  const std::string serialized_reconnect = reconnect_cmd.SerializeAsString();

  EXPECT_CALL(*handler_ptr,
              OnMessage(PayloadType::kControl, serialized_reconnect))
      .Times(2)
      .WillRepeatedly([&](PayloadType, std::string_view) {
        // DispatchWakePayload temporarily sets dispatching_sequence_number_ to
        // 0 for the wake callback, so re-entrant control replies correlate with
        // sequence 0 despite last_seen_sequence_number() == 1.
        browser_actuator::ControlCommand ack;
        ack.mutable_reconnect_session_ack();
        EXPECT_TRUE(session.SendUpstreamMessage(PayloadType::kControl, ack)
                        .has_value());
      });
  EXPECT_CALL(channel,
              SendUpstreamMessage("test_session", PayloadType::kControl,
                                  testing::_, std::optional<int64_t>(0)))
      .Times(2);

  task_environment.FastForwardBy(base::Seconds(10));
  session.OnReconnectWake();
  const base::TimeTicks first_reconnect_time = session.last_activity_time();
  EXPECT_GT(first_reconnect_time, time_before_reconnect);
  EXPECT_EQ(session.last_seen_sequence_number(), 1);
  EXPECT_EQ(session.dispatching_sequence_number(), std::nullopt);

  task_environment.FastForwardBy(base::Seconds(10));
  session.OnReconnectWake();
  EXPECT_GT(session.last_activity_time(), first_reconnect_time);
  EXPECT_EQ(session.last_seen_sequence_number(), 1);
  EXPECT_EQ(session.dispatching_sequence_number(), std::nullopt);

  // reported[0..1] capture the initial wake and sequence-1 stream message;
  // reported[2..3] verify both ReconnectSession wakes report sequence 0 with
  // the reconnect payload.
  ASSERT_EQ(reported.size(), 4u);
  for (size_t i : {2u, 3u}) {
    EXPECT_EQ(reported[i].sequence_number(), 0);
    ASSERT_EQ(reported[i].typed_payloads_size(), 1);
    EXPECT_EQ(reported[i].typed_payloads(0).proto_payload().value(),
              serialized_reconnect);
  }
}

// Verifies that calling OnReconnectWake() on a fresh session leaves
// last_seen_sequence_number_ unset and wake deduplication intact so a
// subsequent OnWakeMessage() still dispatches and advances to sequence 0.
TEST(TransportSessionImplTest,
     OnReconnectWakeBeforeWakeOrStreamPreservesUnseenSequence) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());
  ASSERT_EQ(session.last_seen_sequence_number(), -1);
  ASSERT_FALSE(session.has_last_seen_sequence_number());

  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);
  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();
  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));

  browser_actuator::ControlCommand reconnect_cmd;
  reconnect_cmd.mutable_reconnect_session();
  const std::string serialized_reconnect = reconnect_cmd.SerializeAsString();

  browser_actuator::ControlCommand ack;
  ack.mutable_reconnect_session_ack();

  EXPECT_CALL(*handler_ptr,
              OnMessage(PayloadType::kControl, serialized_reconnect))
      .Times(2)
      .WillRepeatedly([&](PayloadType, std::string_view) {
        EXPECT_TRUE(session.SendUpstreamMessage(PayloadType::kControl, ack)
                        .has_value());
      });
  EXPECT_CALL(channel,
              SendUpstreamMessage("test_session", PayloadType::kControl,
                                  testing::Ref(ack), std::optional<int64_t>(0)))
      .Times(2);

  session.OnReconnectWake();
  EXPECT_EQ(session.last_seen_sequence_number(), -1);
  EXPECT_FALSE(session.has_last_seen_sequence_number());
  EXPECT_EQ(session.dispatching_sequence_number(), std::nullopt);

  // A subsequent initial wake is still accepted because OnReconnectWake left
  // wake deduplication and sequencer state untouched.
  browser_actuator::ControlCommand start_cmd;
  start_cmd.mutable_start_session();
  const std::string serialized_start = start_cmd.SerializeAsString();
  EXPECT_CALL(*handler_ptr, OnMessage(PayloadType::kControl, serialized_start));
  session.OnWakeMessage(PayloadType::kControl, serialized_start);
  EXPECT_EQ(session.last_seen_sequence_number(), 0);
  EXPECT_TRUE(session.has_last_seen_sequence_number());

  // A reconnect wake at sequence 0 preserves last_seen_sequence_number == 0.
  session.OnReconnectWake();
  EXPECT_EQ(session.last_seen_sequence_number(), 0);
  EXPECT_EQ(session.dispatching_sequence_number(), std::nullopt);
}

TEST(TransportSessionImplTest, OnReconnectWakeHandlesSessionDestructionSafely) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  std::unique_ptr<TransportSessionImpl> session;
  session = std::make_unique<TransportSessionImpl>(
      "test_session", channel.GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](std::string_view,
              const browser_actuator::ActuatorDownstreamMessage&) {
            session.reset();
          }));
  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);
  EXPECT_CALL(factory, OnNewSession).Times(0);

  session->OnReconnectWake();
  EXPECT_EQ(session, nullptr);
}

// Verifies that calling OnReconnectWake() re-entrantly inside a sequence-1
// downstream handler sets dispatching_sequence_number() to 0 during the wake,
// restores it to 1 immediately after OnReconnectWake() returns, and clears it
// once the outer ProcessDownstreamMessage() dispatch finishes.
TEST(TransportSessionImplTest,
     OnReconnectWakeInsideDownstreamDispatchRestoresSequence) {
  MockTransportChannel channel;
  TransportHandlerFactoryRegistryImpl registry;
  EXPECT_CALL(channel, GetHandlerFactoryRegistry())
      .WillRepeatedly(testing::Return(&registry));

  TransportSessionImpl session("test_session", channel.GetWeakPtr());
  MockTransportHandlerFactory factory({PayloadType::kControl});
  registry.RegisterFactory(&factory);
  auto handler = std::make_unique<MockTransportHandler>();
  MockTransportHandler* handler_ptr = handler.get();
  EXPECT_CALL(factory, OnNewSession(&session))
      .WillOnce(testing::Return(std::move(handler)));

  browser_actuator::ControlCommand reconnect_cmd;
  reconnect_cmd.mutable_reconnect_session();
  const std::string serialized_reconnect = reconnect_cmd.SerializeAsString();

  browser_actuator::ControlCommand ack;
  ack.mutable_reconnect_session_ack();

  EXPECT_CALL(*handler_ptr,
              OnMessage(PayloadType::kControl, serialized_reconnect))
      .WillOnce([&](PayloadType, std::string_view) {
        EXPECT_EQ(session.dispatching_sequence_number(), 0);
        EXPECT_EQ(session.last_seen_sequence_number(), 1);
        EXPECT_TRUE(session.SendUpstreamMessage(PayloadType::kControl, ack)
                        .has_value());
      });
  EXPECT_CALL(channel, SendUpstreamMessage(
                           "test_session", PayloadType::kControl,
                           testing::Ref(ack), std::optional<int64_t>(0)));

  EXPECT_CALL(*handler_ptr, OnMessage(PayloadType::kControl, "stream-seq-1"))
      .WillOnce([&](PayloadType, std::string_view) {
        EXPECT_EQ(session.dispatching_sequence_number(), 1);
        session.OnReconnectWake();
        // DispatchWakePayload must restore the outer sequence before returning.
        EXPECT_EQ(session.dispatching_sequence_number(), 1);
        EXPECT_EQ(session.last_seen_sequence_number(), 1);
      });

  EXPECT_OK(session.ProcessDownstreamMessage(MakeDownstreamMessage(
      browser_actuator::ACTUATOR_DOWNSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND,
      ExpectedTypeUrl(PayloadType::kControl), "stream-seq-1",
      /*sequence_number=*/1)));
  EXPECT_EQ(session.dispatching_sequence_number(), std::nullopt);
  EXPECT_EQ(session.last_seen_sequence_number(), 1);
}

}  // namespace
}  // namespace stream_transport
