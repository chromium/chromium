// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/session_abort_controller.h"

#include <utility>

#include "base/check_op.h"

SessionAbortController::SessionAbortController() = default;

SessionAbortController::~SessionAbortController() = default;

void SessionAbortController::SetAbortTransportCallback(
    base::OnceClosure abort_transport) {
  {
    base::AutoLock lock(lock_);
    if (!is_aborted_) {
      abort_transport_ = std::move(abort_transport);
      return;
    }
  }
  // AbortRunningCommand() ran before the transport existed, for example while
  // the session command started the browser. Abort the transport now. Thus the
  // command does not wait for the next CDP messages.
  std::move(abort_transport).Run();
}

void SessionAbortController::OnCommandStarted() {
  base::AutoLock lock(lock_);
  ++running_commands_;
}

void SessionAbortController::OnCommandFinished() {
  base::AutoLock lock(lock_);
  CHECK_GT(running_commands_, 0);
  --running_commands_;
}

bool SessionAbortController::AbortRunningCommand() {
  base::OnceClosure abort_transport;
  {
    base::AutoLock lock(lock_);
    if (is_aborted_ || running_commands_ == 0) {
      return false;
    }
    is_aborted_ = true;
    abort_transport = std::move(abort_transport_);
  }
  // Run the callback without the lock. The callback takes the locks of the
  // transport. The callback and its bound state are destroyed here.
  // If the transport does not exist yet, SetAbortTransportCallback() runs the
  // callback later.
  if (abort_transport) {
    std::move(abort_transport).Run();
  }
  return true;
}

ScopedSessionCommand::ScopedSessionCommand(
    scoped_refptr<SessionAbortController> controller)
    : controller_(std::move(controller)) {
  if (controller_) {
    controller_->OnCommandStarted();
  }
}

ScopedSessionCommand::~ScopedSessionCommand() {
  if (controller_) {
    controller_->OnCommandFinished();
  }
}
