// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_PUBLIC_TRANSPORT_HANDLER_FACTORY_H_
#define COMPONENTS_STREAM_TRANSPORT_PUBLIC_TRANSPORT_HANDLER_FACTORY_H_

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "base/values.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_handler.h"

namespace stream_transport {

class TransportSession;

// Factory interface that features implement to receive transport messages for
// a specific PayloadType from the TransportChannel.
class TransportHandlerFactory {
 public:
  virtual ~TransportHandlerFactory() = default;

  // Enum ID for the factory, used to ensure we do not re-register factories of
  // the same type
  virtual FactoryId GetFactoryId() const = 0;

  // Self-reports the payload types handled by this feature.
  virtual std::vector<PayloadType> GetSupportedPayloadTypes() const = 0;

  // Called when a new session starts.
  // The returned unique_ptr is owned by the session.
  virtual std::unique_ptr<TransportHandler> OnNewSession(
      TransportSession* session) = 0;

  // Unpacks and serializes a single `google.protobuf.Any` inner payload for
  // diagnostic display (e.g. chrome://browser-actuator-internals).
  // `type_url` may be empty if omitted by the sender. Returns std::nullopt if
  // this factory does not decode the payload, `type_url` does not match, or
  // parsing fails; diagnostics then fall back to raw Base64 bytes.
  virtual std::optional<base::DictValue> DecodePayloadForDiagnostics(
      PayloadType payload_type,
      MessageDirection direction,
      std::string_view type_url,
      std::string_view serialized_payload) const;
};

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_PUBLIC_TRANSPORT_HANDLER_FACTORY_H_
