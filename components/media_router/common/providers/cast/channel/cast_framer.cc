// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/media_router/common/providers/cast/channel/cast_framer.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_view_util.h"
#include "third_party/openscreen/src/cast/common/channel/message_framer.h"
#include "third_party/openscreen/src/cast/common/channel/proto/cast_channel.pb.h"
#include "third_party/openscreen/src/platform/base/error.h"

namespace cast_channel {
MessageFramer::MessageFramer(scoped_refptr<net::GrowableIOBuffer> input_buffer)
    : input_buffer_(input_buffer), error_(false) {
  Reset();
}

MessageFramer::~MessageFramer() = default;

// static
size_t MessageFramer::MessageHeader::max_body_size() {
  return 65536;
}

// static
size_t MessageFramer::MessageHeader::max_message_size() {
  return sizeof(MessageHeader) + max_body_size();
}

// static
bool MessageFramer::Serialize(const CastMessage& message_proto,
                              std::string* message_data) {
  CHECK(message_data);
  openscreen::ErrorOr<std::vector<uint8_t>> serialized =
      openscreen::cast::message_serialization::Serialize(message_proto);
  if (serialized.is_error()) {
    message_data->clear();
    return false;
  }
  message_data->assign(base::as_string_view(serialized.value()));
  return true;
}

size_t MessageFramer::BytesRequested() {
  size_t bytes_left;
  if (error_) {
    return 0;
  }

  switch (current_element_) {
    case HEADER:
      bytes_left = sizeof(MessageHeader) - message_bytes_received_;
      DCHECK_LE(bytes_left, sizeof(MessageHeader));
      VLOG(2) << "Bytes needed for header: " << bytes_left;
      return bytes_left;
    case BODY:
      bytes_left =
          (body_size_ + sizeof(MessageHeader)) - message_bytes_received_;
      DCHECK_LE(bytes_left, MessageHeader::max_body_size());
      VLOG(2) << "Bytes needed for body: " << bytes_left;
      return bytes_left;
    default:
      NOTREACHED() << "Unhandled packet element type.";
  }
}

std::unique_ptr<CastMessage> MessageFramer::Ingest(size_t num_bytes,
                                                   size_t* message_length,
                                                   ChannelError* error) {
  CHECK(error);
  CHECK(message_length);
  if (error_) {
    *error = ChannelError::INVALID_MESSAGE;
    return nullptr;
  }

  CHECK_EQ(base::checked_cast<int32_t>(message_bytes_received_),
           input_buffer_->offset());
  CHECK_LE(num_bytes, BytesRequested());
  message_bytes_received_ += num_bytes;
  *error = ChannelError::NONE;
  *message_length = 0;
  switch (current_element_) {
    case HEADER:
      if (BytesRequested() == 0) {
        base::span<const uint8_t, sizeof(MessageHeader)> header_bytes =
            input_buffer_->everything().first<sizeof(MessageHeader)>();
        openscreen::ErrorOr<
            openscreen::cast::message_serialization::DeserializeResult>
            result = openscreen::cast::message_serialization::TryDeserialize(
                header_bytes);
        if (result.is_value() ||
            result.error().code() !=
                openscreen::Error::Code::kInsufficientBuffer) {
          VLOG(1) << "Error parsing header.";
          *error = ChannelError::INVALID_MESSAGE;
          error_ = true;
          return nullptr;
        }
        body_size_ = base::U32FromBigEndian(header_bytes);
        current_element_ = BODY;
      }
      break;
    case BODY:
      if (BytesRequested() == 0) {
        base::span<const uint8_t> message_bytes =
            input_buffer_->everything().first(message_bytes_received_);
        openscreen::ErrorOr<
            openscreen::cast::message_serialization::DeserializeResult>
            result = openscreen::cast::message_serialization::TryDeserialize(
                message_bytes);
        if (result.is_error()) {
          VLOG(1) << "Error parsing packet body: " << result.error();
          *error = ChannelError::INVALID_MESSAGE;
          error_ = true;
          return nullptr;
        }
        *message_length = result.value().length - sizeof(MessageHeader);
        Reset();
        return std::make_unique<CastMessage>(std::move(result.value().message));
      }
      break;
    default:
      NOTREACHED() << "Unhandled packet element type.";
  }

  input_buffer_->set_offset(message_bytes_received_);
  return nullptr;
}

void MessageFramer::Reset() {
  current_element_ = HEADER;
  message_bytes_received_ = 0;
  body_size_ = 0;
  input_buffer_->set_offset(0);
}

}  // namespace cast_channel
