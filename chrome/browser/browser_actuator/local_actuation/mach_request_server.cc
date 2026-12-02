// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/mach_request_server.h"

#include <mach/mach.h>
#include <mach/message.h>
#include <servers/bootstrap.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "base/apple/dispatch_source.h"
#include "base/apple/mach_logging.h"
#include "base/apple/scoped_mach_port.h"
#include "base/check.h"
#include "base/location.h"
#include "base/mac/scoped_mach_msg_destroy.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/threading/scoped_blocking_call.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_wire_format.h"
#include "chrome/browser/browser_actuator/local_actuation/peer_verifier.h"

namespace browser_actuator {

namespace {

// Holds one received message: the Mach header, then room for the largest body
// and for the trailer the kernel appends.
struct ReceiveBuffer {
  mach_msg_header_t header;
  std::array<uint8_t,
             kLocalActuationMaxMessageSize - sizeof(mach_msg_header_t) +
                 sizeof(mach_msg_max_trailer_t)>
      body_and_trailer;
};
static_assert(sizeof(ReceiveBuffer) ==
              kLocalActuationMaxMessageSize + sizeof(mach_msg_max_trailer_t));

}  // namespace

// static
std::unique_ptr<MachRequestServer> MachRequestServer::Create(
    const std::string& bootstrap_name,
    std::unique_ptr<PeerVerifier> verifier,
    scoped_refptr<base::SequencedTaskRunner> request_task_runner,
    RequestCallback on_request) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  base::apple::ScopedMachReceiveRight receive_right;
  kern_return_t kr = bootstrap_check_in(
      bootstrap_port, bootstrap_name.c_str(),
      base::apple::ScopedMachReceiveRight::Receiver(receive_right).get());
  if (kr != KERN_SUCCESS) {
    // `BOOTSTRAP_NOT_PRIVILEGED` here usually means that another process has
    // the name checked in.
    BOOTSTRAP_LOG(ERROR, kr) << "bootstrap_check_in " << bootstrap_name;
    return nullptr;
  }

  mach_port_limits_t limits{};
  limits.mpl_qlimit = MACH_PORT_QLIMIT_LARGE;
  kr = mach_port_set_attributes(
      mach_task_self(), receive_right.get(), MACH_PORT_LIMITS_INFO,
      reinterpret_cast<mach_port_info_t>(&limits), MACH_PORT_LIMITS_INFO_COUNT);
  MACH_LOG_IF(ERROR, kr != KERN_SUCCESS, kr) << "mach_port_set_attributes";

  return base::WrapUnique(new MachRequestServer(
      bootstrap_name, std::move(receive_right), std::move(verifier),
      std::move(request_task_runner), std::move(on_request)));
}

MachRequestServer::MachRequestServer(
    const std::string& bootstrap_name,
    base::apple::ScopedMachReceiveRight receive_right,
    std::unique_ptr<PeerVerifier> verifier,
    scoped_refptr<base::SequencedTaskRunner> request_task_runner,
    RequestCallback on_request)
    : verifier_(std::move(verifier)),
      request_task_runner_(std::move(request_task_runner)),
      on_request_(std::move(on_request)),
      receive_right_(std::move(receive_right)) {
  CHECK(verifier_);
  CHECK(request_task_runner_);
  CHECK(on_request_);
  receive_source_ = std::make_unique<base::apple::DispatchSource>(
      bootstrap_name.c_str(), receive_right_.get(), ^{
        HandleRequest();
      });
  receive_source_->Resume();
}

MachRequestServer::~MachRequestServer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Destroying the source waits for a running `HandleRequest()` to return, so
  // do it here, before any other member goes away.
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  receive_source_.reset();
}

void MachRequestServer::HandleRequest() {
  auto buffer = std::make_unique<ReceiveBuffer>();
  mach_msg_header_t& header = buffer->header;
  header.msgh_size = sizeof(ReceiveBuffer);
  header.msgh_local_port = receive_right_.get();

  // Receives without waiting, so a wakeup with nothing queued cannot block this
  // queue. The kernel dequeues and destroys a message that is too large for the
  // buffer (`MACH_RCV_TOO_LARGE`).
  const mach_msg_option_t options =
      MACH_RCV_MSG | MACH_RCV_TIMEOUT |
      MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
      MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);
  mach_msg_return_t mr =
      mach_msg(&header, options, 0, sizeof(ReceiveBuffer), receive_right_.get(),
               /*timeout=*/0, MACH_PORT_NULL);
  if (mr != MACH_MSG_SUCCESS) {
    MACH_LOG(ERROR, mr) << "mach_msg receive";
    return;
  }

  // Destroys the message and the reply right it carries, so the sender's
  // reply port closes.
  base::ScopedMachMsgDestroy scoped_message(&header);
}

}  // namespace browser_actuator
