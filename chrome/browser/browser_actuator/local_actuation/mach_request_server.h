// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_MACH_REQUEST_SERVER_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_MACH_REQUEST_SERVER_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "base/apple/scoped_mach_port.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"

namespace base {
class RefCountedBytes;
class SequencedTaskRunner;
namespace apple {
class DispatchSource;
}  // namespace apple
}  // namespace base

namespace browser_actuator {

class LocalActuationRequest;
class LocalActuationResponse;
class PeerVerifier;

// Serves the local-actuation Mach service under one launchd bootstrap name.
// `local_actuation_wire_format.h` describes the messages. Create and destroy it
// on the same sequence, which must allow blocking.
//
// The server verifies the sender of each request before it parses the
// request's payload. It does not reply to a request that is malformed or whose
// sender it rejects.
class MachRequestServer {
 public:
  // A callback of this type sends `response`, which must have `result` set, to
  // the caller of one request. May be run or destroyed on any sequence.
  using ReplyCallback = base::OnceCallback<void(LocalActuationResponse)>;

  // A callback of this type handles one request from a verified sender. The
  // request's `request` field is set. If the callback destroys `reply` without
  // running it, the caller sees its reply port close.
  using RequestCallback =
      base::RepeatingCallback<void(LocalActuationRequest, ReplyCallback)>;

  // Registers `bootstrap_name` with launchd, which is how callers find the
  // service, and starts receiving. Runs `on_request` on `request_task_runner`
  // for each valid request from a sender that `verifier` accepts. Blocks.
  // Returns nullptr if the name is taken or registration fails. `verifier`,
  // `request_task_runner` and `on_request` must not be null.
  static std::unique_ptr<MachRequestServer> Create(
      const std::string& bootstrap_name,
      std::unique_ptr<PeerVerifier> verifier,
      scoped_refptr<base::SequencedTaskRunner> request_task_runner,
      RequestCallback on_request);

  // As `Create()`, but replies carry `chrome_info_plist` in place of this
  // bundle's `Info.plist`.
  static std::unique_ptr<MachRequestServer> CreateForTesting(
      const std::string& bootstrap_name,
      std::unique_ptr<PeerVerifier> verifier,
      scoped_refptr<base::SequencedTaskRunner> request_task_runner,
      RequestCallback on_request,
      std::vector<uint8_t> chrome_info_plist);

  MachRequestServer(const MachRequestServer&) = delete;
  MachRequestServer& operator=(const MachRequestServer&) = delete;

  // Stops receiving and blocks until any in-progress receive finishes.
  // Requests already posted to `request_task_runner` still run `on_request`,
  // and any `ReplyCallback` not yet run still works afterwards.
  ~MachRequestServer();

 private:
  MachRequestServer(
      const std::string& bootstrap_name,
      base::apple::ScopedMachReceiveRight receive_right,
      std::unique_ptr<PeerVerifier> verifier,
      scoped_refptr<base::SequencedTaskRunner> request_task_runner,
      RequestCallback on_request,
      std::vector<uint8_t> chrome_info_plist);

  static std::unique_ptr<MachRequestServer> CreateWithInfoPlist(
      const std::string& bootstrap_name,
      std::unique_ptr<PeerVerifier> verifier,
      scoped_refptr<base::SequencedTaskRunner> request_task_runner,
      RequestCallback on_request,
      std::vector<uint8_t> chrome_info_plist);

  // Receives one message from `receive_right_`. Runs on the queue of
  // `receive_source_`.
  void HandleRequest();

  // Sends `response` to `reply_port`, with `chrome_info_plist` as the
  // `Info.plist` of the message. May be called on any sequence.
  static void SendReply(
      base::apple::ScopedMachSendRight reply_port,
      scoped_refptr<const base::RefCountedBytes> chrome_info_plist,
      LocalActuationResponse response);

  SEQUENCE_CHECKER(sequence_checker_);

  const std::unique_ptr<PeerVerifier> verifier_;
  const scoped_refptr<base::SequencedTaskRunner> request_task_runner_;
  const RequestCallback on_request_;
  const scoped_refptr<const base::RefCountedBytes> chrome_info_plist_;

  const base::apple::ScopedMachReceiveRight receive_right_;

  // Calls `HandleRequest()` on its own queue whenever `receive_right_` has a
  // message. Set for the whole life of the server.
  std::unique_ptr<base::apple::DispatchSource> receive_source_;
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_MACH_REQUEST_SERVER_H_
