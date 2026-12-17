// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/control_transport_handler.h"

#include <string>
#include <string_view>
#include <utility>

#include "base/logging.h"
#include "base/sequence_checker.h"
#include "components/stream_transport/internal/metrics_utils.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/public/transport_session.h"

namespace stream_transport {

ControlTransportHandler::ControlTransportHandler(
    TransportSession* session,
    CloseChannelCallback close_channel_cb,
    CloseSessionCallback close_session_cb,
    ResendUpstreamCallback resend_upstream_cb)
    : TransportHandler(session),
      close_channel_cb_(std::move(close_channel_cb)),
      close_session_cb_(std::move(close_session_cb)),
      resend_upstream_cb_(std::move(resend_upstream_cb)) {}

ControlTransportHandler::~ControlTransportHandler() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void ControlTransportHandler::OnMessage(PayloadType payload_type,
                                        std::string_view serialized_payload) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  browser_actuator::ControlCommand command;
  if (!command.ParseFromString(serialized_payload)) {
    RecordDownstreamControlCommand(DownstreamControlCommand::kUnspecified);
    DLOG(WARNING) << "Failed to parse ControlCommand payload";
    return;
  }

  switch (command.command_case()) {
    case browser_actuator::ControlCommand::kCloseChannel: {
      RecordDownstreamControlCommand(DownstreamControlCommand::kCloseChannel);
      if (close_channel_cb_) {
        close_channel_cb_.Run();
      }
      break;
    }
    case browser_actuator::ControlCommand::kCloseSession: {
      RecordDownstreamControlCommand(DownstreamControlCommand::kCloseSession);
      if (close_session_cb_ && session()) {
        std::string session_id(session()->GetSessionId());
        close_session_cb_.Run(session_id);
      }
      break;
    }
    case browser_actuator::ControlCommand::kStartSession: {
      RecordDownstreamControlCommand(DownstreamControlCommand::kStartSession);
      browser_actuator::ControlCommand command_ack;
      command_ack.mutable_start_session_ack();
      auto result = SendUpstreamMessage(PayloadType::kControl, command_ack);
      if (!result.has_value()) {
        DLOG(ERROR) << "Failed to send StartSessionAck: "
                    << static_cast<int>(result.error());
      }
      break;
    }
    case browser_actuator::ControlCommand::kStartSessionAck:
      RecordDownstreamControlCommand(
          DownstreamControlCommand::kStartSessionAck);
      break;
    case browser_actuator::ControlCommand::kResendUpstream: {
      RecordDownstreamControlCommand(DownstreamControlCommand::kResendUpstream);
      if (resend_upstream_cb_ && session()) {
        std::string session_id(session()->GetSessionId());
        resend_upstream_cb_.Run(
            session_id, command.resend_upstream().from_sequence_number());
      }
      break;
    }
    case browser_actuator::ControlCommand::kUpstreamUnavailable:
      // `UpstreamUnavailable` is Chrome -> server only; ignore if received
      // downstream.
      RecordDownstreamControlCommand(
          DownstreamControlCommand::kUpstreamUnavailable);
      DLOG(WARNING) << "Ignoring unexpected downstream UpstreamUnavailable";
      break;
    case browser_actuator::ControlCommand::kDownstreamUnavailable:
      RecordDownstreamControlCommand(
          DownstreamControlCommand::kDownstreamUnavailable);
      // TODO(crbug.com/593540340): Request downstream replay on receipt.
      DLOG(WARNING) << "Received DownstreamUnavailable; skipping";
      break;
    case browser_actuator::ControlCommand::kReconnectSession: {
      RecordDownstreamControlCommand(
          DownstreamControlCommand::kReconnectSession);
      browser_actuator::ControlCommand command_ack;
      command_ack.mutable_reconnect_session_ack();
      auto result = SendUpstreamMessage(PayloadType::kControl, command_ack);
      if (!result.has_value()) {
        DLOG(ERROR) << "Failed to send ReconnectSessionAck: "
                    << static_cast<int>(result.error());
      }
      break;
    }
    case browser_actuator::ControlCommand::kReconnectSessionAck:
      // `ReconnectSessionAck` is Chrome -> server only; ignore if received
      // downstream.
      RecordDownstreamControlCommand(
          DownstreamControlCommand::kReconnectSessionAck);
      DLOG(WARNING) << "Ignoring unexpected downstream ReconnectSessionAck";
      break;
    case browser_actuator::ControlCommand::COMMAND_NOT_SET:
      RecordDownstreamControlCommand(DownstreamControlCommand::kUnspecified);
      DLOG(WARNING) << "Received unexpected command case, skipping: "
                    << static_cast<int>(command.command_case());
      break;
  }
}

ControlTransportHandlerFactory::ControlTransportHandlerFactory(
    ControlTransportHandler::CloseChannelCallback close_channel_cb,
    ControlTransportHandler::CloseSessionCallback close_session_cb,
    ControlTransportHandler::ResendUpstreamCallback resend_upstream_cb)
    : close_channel_cb_(std::move(close_channel_cb)),
      close_session_cb_(std::move(close_session_cb)),
      resend_upstream_cb_(std::move(resend_upstream_cb)) {}

ControlTransportHandlerFactory::~ControlTransportHandlerFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

FactoryId ControlTransportHandlerFactory::GetFactoryId() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return FactoryId::kControl;
}

std::vector<PayloadType>
ControlTransportHandlerFactory::GetSupportedPayloadTypes() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return {PayloadType::kControl};
}

std::unique_ptr<TransportHandler> ControlTransportHandlerFactory::OnNewSession(
    TransportSession* session) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::make_unique<ControlTransportHandler>(
      session, close_channel_cb_, close_session_cb_, resend_upstream_cb_);
}

}  // namespace stream_transport
