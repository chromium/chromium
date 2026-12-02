// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CAST_RECEIVER_BROWSER_TEST_CAPTURING_LOCAL_FRAME_H_
#define COMPONENTS_CAST_RECEIVER_BROWSER_TEST_CAPTURING_LOCAL_FRAME_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/test/fake_local_frame.h"
#include "third_party/blink/public/common/messaging/transferable_message.h"
#include "third_party/blink/public/common/messaging/web_message_port.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "url/origin.h"

namespace content {
class RenderFrameHost;
}

namespace cast_receiver {

// Intercepts LocalFrame Mojo messages for a RenderFrameHost to capture
// PostMessageEvent calls and activate the transferred WebMessagePort.
class CapturingLocalFrame : public content::FakeLocalFrame {
 public:
  explicit CapturingLocalFrame(content::RenderFrameHost* rfh);
  CapturingLocalFrame(const CapturingLocalFrame&) = delete;
  CapturingLocalFrame& operator=(const CapturingLocalFrame&) = delete;
  ~CapturingLocalFrame() override;

  // Sends a sentinel LocalFrame RPC and waits for delivery so that all earlier
  // LocalFrame messages (such as PostMessageEvent) have been processed.
  void Flush();

  int post_message_count() const { return post_message_count_; }
  const std::optional<url::Origin>& last_source_origin() const {
    return last_source_origin_;
  }
  const std::optional<url::Origin>& last_target_origin() const {
    return last_target_origin_;
  }
  const std::u16string& last_message() const { return last_message_; }
  blink::WebMessagePort& transferred_port() { return transferred_port_; }

  // content::FakeLocalFrame:
  void PostMessageEvent(
      const std::optional<blink::RemoteFrameToken>& source_frame_token,
      const std::optional<url::Origin>& source_origin,
      const std::optional<url::Origin>& target_origin,
      blink::TransferableMessage message) override;
  void SendInterventionReport(
      const std::string& id,
      const std::string& message,
      const std::optional<blink::FrameToken>& child_frame_token) override;

 private:
  // No-op receiver required to activate a WebMessagePort for posting messages
  // and observing remote pipe closure.
  class NoOpMessageReceiver : public blink::WebMessagePort::MessageReceiver {};

  content::GlobalRenderFrameHostId rfh_id_;
  base::OnceClosure flush_quit_closure_;
  // Must outlive `transferred_port_`, which holds a raw_ptr to its receiver.
  NoOpMessageReceiver port_receiver_;
  int post_message_count_ = 0;
  std::optional<url::Origin> last_source_origin_;
  std::optional<url::Origin> last_target_origin_;
  std::u16string last_message_;
  blink::WebMessagePort transferred_port_;
};

}  // namespace cast_receiver

#endif  // COMPONENTS_CAST_RECEIVER_BROWSER_TEST_CAPTURING_LOCAL_FRAME_H_
