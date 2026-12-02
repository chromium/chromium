// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_receiver/browser/test/capturing_local_frame.h"

#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/test_renderer_host.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/messaging/message_port_channel.h"
#include "third_party/blink/public/common/messaging/message_port_descriptor.h"
#include "third_party/blink/public/common/messaging/string_message_codec.h"
#include "third_party/blink/public/mojom/frame/frame.mojom.h"

namespace cast_receiver {

CapturingLocalFrame::CapturingLocalFrame(content::RenderFrameHost* rfh)
    : rfh_id_(rfh->GetGlobalId()) {
  Init(rfh->GetRemoteAssociatedInterfaces());
  content::RenderFrameHostTester::For(rfh)->ResetLocalFrame();
}

CapturingLocalFrame::~CapturingLocalFrame() {
  if (content::RenderFrameHost* rfh =
          content::RenderFrameHost::FromID(rfh_id_)) {
    rfh->GetRemoteAssociatedInterfaces()->OverrideBinderForTesting(
        blink::mojom::LocalFrame::Name_, base::NullCallback());
  }
}

void CapturingLocalFrame::Flush() {
  content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(rfh_id_);
  CHECK(rfh);
  base::RunLoop run_loop;
  flush_quit_closure_ = run_loop.QuitClosure();
  rfh->SendInterventionReport("", "", /*child_frame=*/nullptr);
  run_loop.Run();
}

void CapturingLocalFrame::PostMessageEvent(
    const std::optional<blink::RemoteFrameToken>& source_frame_token,
    const std::optional<url::Origin>& source_origin,
    const std::optional<url::Origin>& target_origin,
    blink::TransferableMessage message) {
  ++post_message_count_;
  last_source_origin_ = source_origin;
  last_target_origin_ = target_origin;
  std::vector<blink::MessagePortDescriptor> handles =
      blink::MessagePortChannel::ReleaseHandles(message.ports);
  if (handles.size() == 1) {
    transferred_port_ = blink::WebMessagePort::Create(std::move(handles[0]));
    transferred_port_.SetReceiver(
        &port_receiver_, base::SequencedTaskRunner::GetCurrentDefault());
  }
  std::optional<blink::WebMessagePayload> payload =
      blink::DecodeToWebMessagePayload(std::move(message));
  if (payload.has_value()) {
    if (auto* str = std::get_if<std::u16string>(&*payload)) {
      last_message_ = *str;
    }
  }
}

void CapturingLocalFrame::SendInterventionReport(
    const std::string& id,
    const std::string& message,
    const std::optional<blink::FrameToken>& child_frame_token) {
  if (flush_quit_closure_) {
    std::move(flush_quit_closure_).Run();
  }
}

}  // namespace cast_receiver
