// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_MACH_TEST_CLIENT_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_MACH_TEST_CLIENT_H_

#include <mach/mach.h>
#include <mach/message.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/heap_array.h"
#include "components/browser_actuator/local_actuation/proto/local_actuation_ipc.pb.h"

namespace browser_actuator {

// What happened to one request sent by `SendRawMachRequest()`.
struct MachClientResult {
  MachClientResult();
  MachClientResult(MachClientResult&&) noexcept;
  MachClientResult& operator=(MachClientResult&&) noexcept;
  ~MachClientResult();

  // Unset if the request was not sent.
  std::optional<mach_msg_return_t> send_result;
  // Unset if the client did not wait for a reply.
  std::optional<mach_msg_return_t> receive_result;
  // `msgh_id` of the message that arrived on the reply port. It is
  // `MACH_NOTIFY_SEND_ONCE` when the server dropped the request.
  mach_msg_id_t msgh_id = 0;
  // Set only for a well-formed reply.
  std::string chrome_info_plist;
  std::optional<LocalActuationResponse> response;
};

// A request for `SendRawMachRequest()`. Tests can make it malformed.
struct RawMachRequest {
  RawMachRequest();
  RawMachRequest(RawMachRequest&&) noexcept;
  RawMachRequest& operator=(RawMachRequest&&) noexcept;
  ~RawMachRequest();

  // If false, the request carries no reply port and the client does not wait
  // for a reply.
  bool attach_reply_port = true;
  // A whole message, starting with `mach_msg_header_t`, with `msgh_size` and
  // `msgh_id` set. `SendRawMachRequest()` sets `msgh_bits` and the ports.
  base::HeapArray<uint8_t> message;
};

// Sends `raw` to `service_port` and, if it has a reply port, waits for the
// reply. Blocks, so a test whose request handler runs on the current sequence
// must call `SendRawMachRequestOnThreadPool()` instead.
MachClientResult SendRawMachRequest(mach_port_t service_port,
                                    RawMachRequest raw);

// Runs `SendRawMachRequest()` on the thread pool and runs tasks on the current
// sequence until it returns.
MachClientResult SendRawMachRequestOnThreadPool(mach_port_t service_port,
                                                RawMachRequest raw);

// Sends `request`, with `caller_info_plist` as the sender's `Info.plist`,
// through `SendRawMachRequestOnThreadPool()`.
MachClientResult SendLocalActuationRequestOnThreadPool(
    mach_port_t service_port,
    std::string_view caller_info_plist,
    const LocalActuationRequest& request);

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_MACH_TEST_CLIENT_H_
