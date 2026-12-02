// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_MACH_REQUEST_SERVER_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_MACH_REQUEST_SERVER_H_

#include <memory>
#include <string>

#include "base/apple/scoped_mach_port.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"

namespace base {
class SequencedTaskRunner;
namespace apple {
class DispatchSource;
}  // namespace apple
}  // namespace base

namespace browser_actuator {

class LocalActuationRequest;
class LocalActuationResponse;
class PeerVerifier;

// Receives requests for the local-actuation Mach service under one launchd
// bootstrap name. Create and destroy it on the same sequence, which must allow
// blocking.
//
// TODO(b/534995082): Verify senders, run `on_request`, and send replies. Every
// message is discarded for now.
class MachRequestServer {
 public:
  // A callback of this type sends `response` to the caller of one request. May
  // be run or destroyed on any sequence.
  using ReplyCallback = base::OnceCallback<void(LocalActuationResponse)>;

  // A callback of this type handles one request. If it destroys `reply`
  // without running it, the caller sees its reply port close.
  using RequestCallback =
      base::RepeatingCallback<void(LocalActuationRequest, ReplyCallback)>;

  // Registers `bootstrap_name` with launchd, which is how callers find the
  // service, and starts receiving. Blocks. Returns nullptr if the name is taken
  // or registration fails. `verifier`, `request_task_runner` and `on_request`
  // must not be null.
  static std::unique_ptr<MachRequestServer> Create(
      const std::string& bootstrap_name,
      std::unique_ptr<PeerVerifier> verifier,
      scoped_refptr<base::SequencedTaskRunner> request_task_runner,
      RequestCallback on_request);

  MachRequestServer(const MachRequestServer&) = delete;
  MachRequestServer& operator=(const MachRequestServer&) = delete;

  // Stops receiving. Blocks until a message being received has been handled.
  ~MachRequestServer();

 private:
  MachRequestServer(
      const std::string& bootstrap_name,
      base::apple::ScopedMachReceiveRight receive_right,
      std::unique_ptr<PeerVerifier> verifier,
      scoped_refptr<base::SequencedTaskRunner> request_task_runner,
      RequestCallback on_request);

  // Receives one message from `receive_right_`. Runs on the queue of
  // `receive_source_`.
  void HandleRequest();

  SEQUENCE_CHECKER(sequence_checker_);

  const std::unique_ptr<PeerVerifier> verifier_;
  const scoped_refptr<base::SequencedTaskRunner> request_task_runner_;
  const RequestCallback on_request_;

  const base::apple::ScopedMachReceiveRight receive_right_;

  // Calls `HandleRequest()` on its own queue whenever `receive_right_` has a
  // message. Set for the whole life of the server.
  std::unique_ptr<base::apple::DispatchSource> receive_source_;
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_MACH_REQUEST_SERVER_H_
