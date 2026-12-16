// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/remote_open_url/url_forwarder_control_message_handler.h"

#include <memory>

#include "base/containers/span.h"
#include "remoting/base/compound_buffer.h"
#include "remoting/host/remote_open_url/fake_url_forwarder_configurator.h"
#include "remoting/protocol/fake_message_pipe.h"
#include "remoting/protocol/fake_message_pipe_wrapper.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {

TEST(UrlForwarderControlMessageHandlerTest, MalformedMessageIgnored) {
  protocol::FakeMessagePipe fake_pipe(/*asynchronous=*/false);
  // UrlForwarderControlMessageHandler is self-owned and deleted when the pipe
  // closes.
  new UrlForwarderControlMessageHandler(
      std::make_unique<FakeUrlForwarderConfigurator>(),
      UrlForwarderControlMessageHandler::kDataChannelName, fake_pipe.Wrap());
  fake_pipe.OpenPipe();

  auto buffer = std::make_unique<CompoundBuffer>();
  buffer->AppendCopyOf(base::byte_span_from_cstring("\xff\xff\xff\xff\xff"));
  buffer->Lock();
  fake_pipe.Receive(std::move(buffer));

  EXPECT_TRUE(fake_pipe.sent_messages().empty());

  fake_pipe.ClosePipe();
}

}  // namespace remoting
