// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_TEST_SUPPORT_FAKE_TRANSPORT_SESSION_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_TEST_SUPPORT_FAKE_TRANSPORT_SESSION_H_

#include <cstddef>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/types/expected.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_session.h"

namespace google::protobuf {
class MessageLite;
}  // namespace google::protobuf

namespace actor {

// In-process `TransportSession` that records upstream actuation messages sent
// by `ActuationTransportHandler` without requiring network transport.
class FakeTransportSession : public stream_transport::TransportSession {
 public:
  FakeTransportSession();
  ~FakeTransportSession() override;

  // stream_transport::TransportSession:
  std::string_view GetSessionId() const override;
  base::expected<void, stream_transport::SendUpstreamMessageError>
  SendUpstreamMessage(stream_transport::PayloadType payload_type,
                      const google::protobuf::MessageLite& message) override;
  void OnWakeMessage(stream_transport::PayloadType payload_type,
                     std::string_view serialized_payload) override;
  void Close() override;

  // Every message sent upstream, oldest first.
  const std::vector<proto::BrowserToServerPayload>& sent_messages() const {
    return sent_messages_;
  }

  // Returns once `count` messages have been sent upstream in total, running
  // the current sequence's tasks until then.
  void WaitForSentMessages(size_t count);

 private:
  std::vector<proto::BrowserToServerPayload> sent_messages_;
  // Set while `WaitForSentMessages()` waits for `wait_count_` messages.
  size_t wait_count_ = 0;
  base::OnceClosure quit_when_sent_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_TEST_SUPPORT_FAKE_TRANSPORT_SESSION_H_
