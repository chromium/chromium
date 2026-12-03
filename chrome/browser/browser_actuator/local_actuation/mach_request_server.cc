// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/mach_request_server.h"

#include <bsm/libbsm.h>
#include <mach/mach.h>
#include <mach/message.h>
#include <servers/bootstrap.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/apple/dispatch_source.h"
#include "base/apple/mach_logging.h"
#include "base/apple/scoped_mach_port.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/containers/buffer_iterator.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/mac/info_plist_data.h"
#include "base/mac/scoped_mach_msg_destroy.h"
#include "base/memory/ptr_util.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/threading/scoped_blocking_call.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_wire_format.h"
#include "chrome/browser/browser_actuator/local_actuation/peer_verifier.h"
#include "components/browser_actuator/local_actuation/proto/local_actuation_ipc.pb.h"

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
  return CreateWithInfoPlist(
      bootstrap_name, std::move(verifier), std::move(request_task_runner),
      std::move(on_request), base::mac::OuterBundleCachedInfoPlistData());
}

// static
std::unique_ptr<MachRequestServer> MachRequestServer::CreateForTesting(
    const std::string& bootstrap_name,
    std::unique_ptr<PeerVerifier> verifier,
    scoped_refptr<base::SequencedTaskRunner> request_task_runner,
    RequestCallback on_request,
    std::vector<uint8_t> chrome_info_plist) {
  CHECK_IS_TEST();
  return CreateWithInfoPlist(
      bootstrap_name, std::move(verifier), std::move(request_task_runner),
      std::move(on_request), std::move(chrome_info_plist));
}

// static
std::unique_ptr<MachRequestServer> MachRequestServer::CreateWithInfoPlist(
    const std::string& bootstrap_name,
    std::unique_ptr<PeerVerifier> verifier,
    scoped_refptr<base::SequencedTaskRunner> request_task_runner,
    RequestCallback on_request,
    std::vector<uint8_t> chrome_info_plist) {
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
      std::move(request_task_runner), std::move(on_request),
      std::move(chrome_info_plist)));
}

MachRequestServer::MachRequestServer(
    const std::string& bootstrap_name,
    base::apple::ScopedMachReceiveRight receive_right,
    std::unique_ptr<PeerVerifier> verifier,
    scoped_refptr<base::SequencedTaskRunner> request_task_runner,
    RequestCallback on_request,
    std::vector<uint8_t> chrome_info_plist)
    : verifier_(std::move(verifier)),
      request_task_runner_(std::move(request_task_runner)),
      on_request_(std::move(on_request)),
      chrome_info_plist_(base::MakeRefCounted<base::RefCountedBytes>(
          std::move(chrome_info_plist))),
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

  // On early return, destroys the message and the reply right it carries, so
  // the sender's reply port closes.
  base::ScopedMachMsgDestroy scoped_message(&header);

  if (header.msgh_id != kLocalActuationRequestMsgId ||
      header.msgh_size < kLocalActuationMinMessageSize ||
      header.msgh_size > kLocalActuationMaxMessageSize ||
      MACH_MSGH_BITS_IS_COMPLEX(header.msgh_bits) ||
      header.msgh_remote_port == MACH_PORT_NULL ||
      MACH_MSGH_BITS_REMOTE(header.msgh_bits) != MACH_MSG_TYPE_PORT_SEND_ONCE) {
    LOG(ERROR) << "Dropping unexpected local actuation message (id "
               << header.msgh_id << ")";
    return;
  }

  const base::span<const uint8_t> body_and_trailer(buffer->body_and_trailer);
  std::optional<ParsedLocalActuationMessage> parsed =
      ParseLocalActuationWireBody(
          body_and_trailer.first(header.msgh_size - sizeof(mach_msg_header_t)));
  if (!parsed.has_value()) {
    LOG(ERROR) << "Dropping malformed local actuation request";
    return;
  }

  // Authenticate the sender against the kernel-supplied audit token before
  // touching `parsed->payload` so unauthenticated callers never reach C++
  // protobuf deserialization in the browser process.
  mach_msg_audit_trailer_t trailer;
  base::byte_span_from_ref(trailer).copy_from(
      body_and_trailer
          .subspan(round_msg(header.msgh_size) - sizeof(mach_msg_header_t))
          .first<sizeof(trailer)>());
  if (trailer.msgh_trailer_type != MACH_MSG_TRAILER_FORMAT_0 ||
      trailer.msgh_trailer_size < sizeof(mach_msg_audit_trailer_t)) {
    LOG(ERROR) << "Dropping local actuation request with invalid audit trailer";
    return;
  }
  if (!verifier_->Verify(trailer.msgh_audit, parsed->info_plist)) {
    LOG(ERROR) << "Rejecting local actuation request from unverified peer (pid "
               << audit_token_to_pid(trailer.msgh_audit) << ")";
    return;
  }

  // From here on the sender is a verified peer and gets a reply. Take the
  // reply right out of the message so destroying the rest doesn't drop it.
  base::apple::ScopedMachSendRight reply_port(header.msgh_remote_port);
  header.msgh_remote_port = MACH_PORT_NULL;
  header.msgh_bits &= ~MACH_MSGH_BITS_REMOTE_MASK;

  LocalActuationRequest request;
  if (!request.ParseFromArray(parsed->payload.data(), parsed->payload.size())) {
    LocalActuationResponse response;
    response.set_error(LocalActuationResponse::INVALID_REQUEST);
    SendReply(std::move(reply_port), chrome_info_plist_, std::move(response));
    return;
  }
  if (request.request_case() == LocalActuationRequest::REQUEST_NOT_SET) {
    LocalActuationResponse response;
    response.set_error(LocalActuationResponse::UNSUPPORTED_REQUEST);
    SendReply(std::move(reply_port), chrome_info_plist_, std::move(response));
    return;
  }

  ReplyCallback reply = base::BindOnce(
      &MachRequestServer::SendReply, std::move(reply_port), chrome_info_plist_);
  request_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(on_request_, std::move(request), std::move(reply)));
}

// static
void MachRequestServer::SendReply(
    base::apple::ScopedMachSendRight reply_port,
    scoped_refptr<const base::RefCountedBytes> chrome_info_plist,
    LocalActuationResponse response) {
  CHECK(response.result_case() != LocalActuationResponse::RESULT_NOT_SET);
  std::string payload;
  if (!response.SerializeToString(&payload)) {
    LOG(ERROR) << "Failed to serialize LocalActuationResponse";
    return;
  }

  base::HeapArray<uint8_t> buffer = BuildLocalActuationWireMessage(
      kLocalActuationReplyMsgId, base::span(*chrome_info_plist),
      base::as_byte_span(payload));
  if (buffer.empty()) {
    return;
  }

  auto* header = base::BufferIterator<uint8_t>(buffer.as_span())
                     .MutableObject<mach_msg_header_t>();
  header->msgh_bits = MACH_MSGH_BITS_REMOTE(MACH_MSG_TYPE_MOVE_SEND_ONCE);
  header->msgh_remote_port = reply_port.get();

  // A send to a send-once right does not block, so no timeout is needed.
  mach_msg_return_t mr =
      mach_msg(header, MACH_SEND_MSG, header->msgh_size, 0, MACH_PORT_NULL,
               MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
  if (mr == MACH_MSG_SUCCESS) {
    // The kernel consumed the right.
    std::ignore = reply_port.release();
  } else if (mr == MACH_SEND_INVALID_DEST) {
    MACH_VLOG(1, mr) << "mach_msg send reply";
  } else {
    MACH_LOG(ERROR, mr) << "mach_msg send reply";
  }
}

}  // namespace browser_actuator
