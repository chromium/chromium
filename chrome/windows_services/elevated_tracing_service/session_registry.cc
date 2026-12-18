// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/windows_services/elevated_tracing_service/session_registry.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/synchronization/lock.h"
#include "base/time/time.h"

namespace elevated_tracing_service {

namespace {

DWORD ToWin32Timeout(base::TimeDelta timeout) {
  CHECK(!timeout.is_negative());
  if (timeout.is_max()) {
    return INFINITE;
  }
  if (timeout.is_zero()) {
    return 0;
  }
  // Clamp finite positive durations below INFINITE (0xFFFFFFFF) so a large
  // finite timeout never turns into an infinite wait.
  return std::min<DWORD>(
      base::saturated_cast<DWORD>(timeout.InMillisecondsRoundedUp()),
      INFINITE - 1);
}

}  // namespace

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
  CHECK(!client_process.is_current());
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

void SessionRegistry::WaitForShutdown(base::TimeDelta activation_timeout) {
  CHECK(!wait_started_.test_and_set());
  // Wait for the shutdown event or the session registration event (in that
  // order) during service startup so that if both are already signaled,
  // shutdown wins immediately. Give up after `activation_timeout` if no client
  // activates a session.
  std::array<HANDLE, 2> startup_handles = {shutdown_event_.handle(),
                                           session_registered_event_.handle()};
  DWORD result = ::WaitForMultipleObjects(
      static_cast<DWORD>(startup_handles.size()), startup_handles.data(),
      /*bWaitAll=*/FALSE, ToWin32Timeout(activation_timeout));
  PCHECK(result != WAIT_FAILED);
  if (result == WAIT_OBJECT_0 + 1 ||
      result == static_cast<DWORD>(WAIT_TIMEOUT)) {
    // Take ownership of `client_process_` on the stack so the handle remains
    // valid throughout the wait below even if `RequestShutdown()` runs
    // concurrently. Checking `state_` under `lock_` makes the
    // timeout/registration boundary atomic: if `RegisterActiveSession()` won
    // the lock before the timeout took effect, honor the active session;
    // otherwise transition `kIdle` -> `kStopping` so any subsequent
    // `RegisterActiveSession()` fails with `kStopping`.
    base::Process client_process;
    {
      base::AutoLock lock(lock_);
      switch (state_) {
        case State::kIdle:
          CHECK_EQ(result, static_cast<DWORD>(WAIT_TIMEOUT));
          state_ = State::kStopping;
          shutdown_event_.Signal();
          break;
        case State::kActive:
          client_process = std::move(client_process_);
          break;
        case State::kStopping:
          break;
      }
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
