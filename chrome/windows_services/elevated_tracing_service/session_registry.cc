// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/windows_services/elevated_tracing_service/session_registry.h"

#include <windows.h>

#include <array>
#include <utility>

#include "base/check.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/synchronization/lock.h"

namespace elevated_tracing_service {

// SessionRegistry::ScopedSession ----------------------------------------------

SessionRegistry::ScopedSession::ScopedSession(
    scoped_refptr<SessionRegistry> registry)
    : registry_(std::move(registry)) {}

SessionRegistry::ScopedSession::~ScopedSession() {
  registry_->RequestShutdown();
}

// SessionRegistry -------------------------------------------------------------

SessionRegistry::SessionRegistry() = default;

SessionRegistry::~SessionRegistry() = default;

base::expected<std::unique_ptr<SessionRegistry::ScopedSession>,
               SessionRegistry::RegisterError>
SessionRegistry::RegisterActiveSession(base::Process client_process) {
  CHECK(client_process.IsValid());
  {
    base::AutoLock lock(lock_);
    switch (state_) {
      case State::kIdle:
        break;
      case State::kActive:
        return base::unexpected(RegisterError::kSessionInProgress);
      case State::kStopping:
        return base::unexpected(RegisterError::kStopping);
    }
    state_ = State::kActive;
    client_process_ = std::move(client_process);
  }
  session_registered_event_.Signal();
  return base::WrapUnique(new ScopedSession(base::WrapRefCounted(this)));
}

bool SessionRegistry::IsStopping() const {
  base::AutoLock lock(lock_);
  return state_ == State::kStopping;
}

void SessionRegistry::RequestShutdown() {
  base::AutoLock lock(lock_);
  if (state_ == State::kStopping) {
    return;
  }
  state_ = State::kStopping;
  client_process_.Close();
  shutdown_event_.Signal();
}

void SessionRegistry::WaitForShutdown() {
  CHECK(!wait_started_.test_and_set());
  // Wait for the shutdown event or the session registration event (in that
  // order) during service startup so that if both are already signaled,
  // shutdown wins immediately.
  std::array<HANDLE, 2> startup_handles = {shutdown_event_.handle(),
                                           session_registered_event_.handle()};
  DWORD result = ::WaitForMultipleObjects(
      static_cast<DWORD>(startup_handles.size()), startup_handles.data(),
      /*bWaitAll=*/FALSE, /*dwMilliseconds=*/INFINITE);
  PCHECK(result != WAIT_FAILED);
  if (result == WAIT_OBJECT_0 + 1) {
    // Take ownership of `client_process_` on the stack so the handle remains
    // valid throughout the wait below even if `RequestShutdown()` runs
    // concurrently.
    base::Process client_process;
    {
      base::AutoLock lock(lock_);
      client_process = std::move(client_process_);
    }
    if (client_process.IsValid()) {
      // Wait for the shutdown event or client process termination once a
      // session has been registered.
      std::array<HANDLE, 2> session_handles = {shutdown_event_.handle(),
                                               client_process.Handle()};
      result = ::WaitForMultipleObjects(
          static_cast<DWORD>(session_handles.size()), session_handles.data(),
          /*bWaitAll=*/FALSE, /*dwMilliseconds=*/INFINITE);
      PCHECK(result != WAIT_FAILED);
    }
  }
  // Transition to `kStopping` if woken by client process termination.
  RequestShutdown();
}

}  // namespace elevated_tracing_service
