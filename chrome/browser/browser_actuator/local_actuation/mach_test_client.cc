// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/mach_test_client.h"

#include <mach/mach.h>
#include <mach/message.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/apple/scoped_mach_port.h"
#include "base/containers/buffer_iterator.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_wire_format.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {

MachClientResult::MachClientResult() = default;
MachClientResult::MachClientResult(MachClientResult&&) noexcept = default;
MachClientResult& MachClientResult::operator=(MachClientResult&&) noexcept =
    default;
MachClientResult::~MachClientResult() = default;

RawMachRequest::RawMachRequest() = default;
RawMachRequest::RawMachRequest(RawMachRequest&&) noexcept = default;
RawMachRequest& RawMachRequest::operator=(RawMachRequest&&) noexcept = default;
RawMachRequest::~RawMachRequest() = default;

MachClientResult SendRawMachRequest(mach_port_t service_port,
                                    RawMachRequest raw) {
  MachClientResult result;
  if (raw.message.size() < sizeof(mach_msg_header_t)) {
    ADD_FAILURE() << "RawMachRequest message smaller than mach_msg_header_t: "
                  << raw.message.size();
    return result;
  }

  auto* header = base::BufferIterator<uint8_t>(raw.message.as_span())
                     .MutableObject<mach_msg_header_t>();
  header->msgh_remote_port = service_port;

  base::apple::ScopedMachReceiveRight reply_port;
  if (raw.attach_reply_port) {
    kern_return_t kr = mach_port_allocate(
        mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
        base::apple::ScopedMachReceiveRight::Receiver(reply_port).get());
    if (kr != KERN_SUCCESS) {
      ADD_FAILURE() << "mach_port_allocate failed: " << kr;
      return result;
    }
    header->msgh_bits =
        MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
    header->msgh_local_port = reply_port.get();
  } else {
    header->msgh_bits = MACH_MSGH_BITS_REMOTE(MACH_MSG_TYPE_COPY_SEND);
    header->msgh_local_port = MACH_PORT_NULL;
  }

  result.send_result =
      mach_msg(header, MACH_SEND_MSG, header->msgh_size, 0, MACH_PORT_NULL,
               MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
  if (result.send_result != MACH_MSG_SUCCESS || !raw.attach_reply_port) {
    return result;
  }

  auto reply = base::HeapArray<uint8_t>::WithSize(
      kLocalActuationMaxMessageSize + sizeof(mach_msg_max_trailer_t));
  auto* reply_header = base::BufferIterator<uint8_t>(reply.as_span())
                           .MutableObject<mach_msg_header_t>();
  reply_header->msgh_size = reply.size();
  reply_header->msgh_local_port = reply_port.get();
  result.receive_result =
      mach_msg(reply_header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, reply.size(),
               reply_port.get(),
               base::checked_cast<mach_msg_timeout_t>(
                   TestTimeouts::action_timeout().InMilliseconds()),
               MACH_PORT_NULL);
  if (result.receive_result != MACH_MSG_SUCCESS) {
    return result;
  }

  result.msgh_id = reply_header->msgh_id;
  if (result.msgh_id != kLocalActuationReplyMsgId ||
      reply_header->msgh_size < sizeof(mach_msg_header_t) ||
      reply_header->msgh_size > reply.size()) {
    return result;
  }

  std::optional<ParsedLocalActuationMessage> parsed =
      ParseLocalActuationWireBody(reply.first(reply_header->msgh_size)
                                      .subspan(sizeof(mach_msg_header_t)));
  if (!parsed.has_value()) {
    ADD_FAILURE() << "Malformed reply wire body";
    return result;
  }

  result.chrome_info_plist.assign(parsed->info_plist.begin(),
                                  parsed->info_plist.end());
  LocalActuationResponse response;
  if (response.ParseFromArray(parsed->payload.data(), parsed->payload.size())) {
    result.response = std::move(response);
  } else {
    ADD_FAILURE() << "Failed to parse LocalActuationResponse";
  }
  return result;
}

MachClientResult SendRawMachRequestOnThreadPool(mach_port_t service_port,
                                                RawMachRequest raw) {
  base::test::TestFuture<MachClientResult> future;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&SendRawMachRequest, service_port, std::move(raw)),
      future.GetCallback());
  return future.Take();
}

MachClientResult SendLocalActuationRequestOnThreadPool(
    mach_port_t service_port,
    std::string_view caller_info_plist,
    const LocalActuationRequest& request) {
  std::string serialized;
  if (!request.SerializeToString(&serialized)) {
    ADD_FAILURE() << "Failed to serialize LocalActuationRequest";
    return {};
  }
  RawMachRequest raw;
  raw.message = BuildLocalActuationWireMessage(
      kLocalActuationRequestMsgId, base::as_byte_span(caller_info_plist),
      base::as_byte_span(serialized));
  if (raw.message.empty()) {
    ADD_FAILURE() << "Failed to build the LocalActuationRequest message";
    return {};
  }
  return SendRawMachRequestOnThreadPool(service_port, std::move(raw));
}

}  // namespace browser_actuator
