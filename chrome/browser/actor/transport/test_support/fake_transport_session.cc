// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/test_support/fake_transport_session.h"

#include <cstddef>
#include <string_view>
#include <utility>

#include "base/run_loop.h"
#include "base/types/expected.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/stream_transport/public/common.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/protobuf/src/google/protobuf/message_lite.h"

namespace actor {

FakeTransportSession::FakeTransportSession() = default;

FakeTransportSession::~FakeTransportSession() = default;

std::string_view FakeTransportSession::GetSessionId() const {
  return "session";
}

base::expected<void, stream_transport::SendUpstreamMessageError>
FakeTransportSession::SendUpstreamMessage(
    stream_transport::PayloadType payload_type,
    const google::protobuf::MessageLite& message) {
  EXPECT_EQ(payload_type, stream_transport::PayloadType::kActuation);
  proto::BrowserToServerPayload upstream;
  EXPECT_TRUE(upstream.ParseFromString(message.SerializeAsString()));
  sent_messages_.push_back(std::move(upstream));
  if (quit_when_sent_ && sent_messages_.size() >= wait_count_) {
    std::move(quit_when_sent_).Run();
  }
  return {};
}

void FakeTransportSession::OnWakeMessage(
    stream_transport::PayloadType payload_type,
    std::string_view serialized_payload) {}

void FakeTransportSession::Close() {}

void FakeTransportSession::WaitForSentMessages(size_t count) {
  if (sent_messages_.size() >= count) {
    return;
  }
  base::RunLoop run_loop;
  wait_count_ = count;
  quit_when_sent_ = run_loop.QuitClosure();
  run_loop.Run();
}

}  // namespace actor
