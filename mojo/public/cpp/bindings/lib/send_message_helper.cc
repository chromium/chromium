// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/lib/send_message_helper.h"

#include <tuple>
#include <utility>

#include "base/compiler_specific.h"
#include "base/trace_event/typed_macros.h"
#include "mojo/public/cpp/bindings/lib/responder_thunk.h"
#include "mojo/public/cpp/bindings/message.h"

namespace mojo {
namespace internal {

NOINLINE void SendMojoMessage(MessageReceiver& receiver,
                              OutgoingMessageStorage& storage) {
  Message& message = storage.get();
  uint64_t flow_id = message.GetTraceId();
  bool is_sync_non_response = message.has_flag(Message::kFlagIsSync) &&
                              !message.has_flag(Message::kFlagIsResponse);
  TRACE_EVENT_INSTANT("toplevel.flow,mojom.flow", "Send mojo message",
                      perfetto::Flow::Global(flow_id));

  std::ignore = receiver.Accept(&message);

  // If this is a sync message which has received just received a reply, connect
  // the point which received the sync reply (us) to the flow.
  if (is_sync_non_response) {
    TRACE_EVENT_INSTANT("toplevel.flow,mojom.flow", "Receive mojo sync reply",
                        perfetto::Flow::Global(flow_id));
  }
  storage.Destroy();
}

void SendMojoMessage(MessageReceiverWithResponder& receiver,
                     Message& message,
                     std::unique_ptr<MessageReceiver> responder) {
  uint64_t flow_id = message.GetTraceId();
  bool is_sync_non_response = message.has_flag(Message::kFlagIsSync) &&
                              !message.has_flag(Message::kFlagIsResponse);
  TRACE_EVENT_INSTANT("toplevel.flow,mojom.flow", "Send mojo message",
                      perfetto::Flow::Global(flow_id));

  std::ignore = receiver.AcceptWithResponder(&message, std::move(responder));

  // If this is a sync message which has received just received a reply, connect
  // the point which received the sync reply (us) to the flow.
  if (is_sync_non_response) {
    TRACE_EVENT_INSTANT("toplevel.flow,mojom.flow", "Receive mojo sync reply",
                        perfetto::Flow::Global(flow_id));
  }
}

NOINLINE void SendMojoMessage(MessageReceiverWithResponder& receiver,
                              OutgoingMessageStorage& storage,
                              std::unique_ptr<MessageReceiver> responder) {
  SendMojoMessage(receiver, storage.get(), std::move(responder));
  storage.Destroy();
}

void SendMojoMessage(ResponderThunk& responder, Message& message) {
  uint64_t flow_id = message.GetTraceId();
  TRACE_EVENT_INSTANT("toplevel.flow,mojom.flow", "Send mojo message",
                      perfetto::Flow::Global(flow_id));

  std::ignore = responder.Accept(&message);
}

}  // namespace internal
}  // namespace mojo
