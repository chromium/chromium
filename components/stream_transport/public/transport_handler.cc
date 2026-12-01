// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/public/transport_handler.h"

#include <optional>
#include <string_view>

#include "base/values.h"
#include "components/stream_transport/public/transport_handler_factory.h"
#include "components/stream_transport/public/transport_session.h"

namespace stream_transport {

TransportHandler::TransportHandler(TransportSession* session)
    : session_(session) {}

TransportHandler::~TransportHandler() = default;

base::expected<void, SendUpstreamMessageError>
TransportHandler::SendUpstreamMessage(
    PayloadType payload_type,
    const google::protobuf::MessageLite& message) {
  if (!session_) {
    return base::unexpected(SendUpstreamMessageError::kChannelDisconnected);
  }
  return session_->SendUpstreamMessage(payload_type, message);
}

void TransportHandler::CloseSession() {
  if (session_) {
    session_->Close();
  }
}

std::optional<base::DictValue>
TransportHandlerFactory::DecodePayloadForDiagnostics(
    PayloadType payload_type,
    MessageDirection direction,
    std::string_view type_url,
    std::string_view serialized_payload) const {
  return std::nullopt;
}

}  // namespace stream_transport
