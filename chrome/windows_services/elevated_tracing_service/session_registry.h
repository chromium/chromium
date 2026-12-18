// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_WINDOWS_SERVICES_ELEVATED_TRACING_SERVICE_SESSION_REGISTRY_H_
#define CHROME_WINDOWS_SERVICES_ELEVATED_TRACING_SERVICE_SESSION_REGISTRY_H_

#include <atomic>
#include <memory>

#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/process/process.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/types/expected.h"

namespace elevated_tracing_service {

// A registry that admits at most one tracing session over the lifetime of the
// service process and coordinates shutdown when the session is destroyed, its
// client process terminates, or shutdown is explicitly requested.
class SessionRegistry : public base::RefCountedThreadSafe<SessionRegistry> {
 public:
  class ScopedSession {
   public:
    ScopedSession(const ScopedSession&) = delete;
    ScopedSession& operator=(const ScopedSession&) = delete;
    ~ScopedSession();

   private:
    friend class SessionRegistry;
    explicit ScopedSession(scoped_refptr<SessionRegistry> registry);

    scoped_refptr<SessionRegistry> registry_;
  };

  enum class RegisterError {
    kSessionInProgress,
    kStopping,
  };

  SessionRegistry();
  SessionRegistry(const SessionRegistry&) = delete;
  SessionRegistry& operator=(const SessionRegistry&) = delete;

  // Registers `client_process` (which must hold a valid, non-pseudo handle
  // with SYNCHRONIZE rights; i.e., not `base::Process::Current()`) as the
  // single active session. Returns a scoper to be destroyed along with the
  // session, or an error if a session is already active or shutdown has begun.
  // May be called on any thread.
  base::expected<std::unique_ptr<ScopedSession>, RegisterError>
  RegisterActiveSession(base::Process client_process);

  // Returns true if shutdown has already been requested. May be called on any
  // thread.
  bool IsStopping() const;

  // Requests shutdown of the service. Transitions the registry to the stopping
  // state (rejecting any future `RegisterActiveSession()` calls) and signals
  // `WaitForShutdown()` to return. Idempotent and safe to call from any thread.
  void RequestShutdown();

  // Blocks until `RequestShutdown()` is called, the active `ScopedSession` is
  // destroyed, the active session's client process terminates, or
  // `activation_timeout` elapses before any session is registered. Transitions
  // the registry to the stopping state before returning. Must be called at most
  // once.
  void WaitForShutdown(base::TimeDelta activation_timeout);

 private:
  enum class State {
    kIdle,
    kActive,
    kStopping,
  };

  friend class base::RefCountedThreadSafe<SessionRegistry>;
  ~SessionRegistry();

  mutable base::Lock lock_;
  State state_ GUARDED_BY(lock_) = State::kIdle;
  base::Process client_process_ GUARDED_BY(lock_);

  // Enforces that `WaitForShutdown()` is called at most once.
  std::atomic_flag wait_started_;

  // Manual-reset events signaled when a session is registered or shutdown is
  // requested, respectively.
  base::WaitableEvent session_registered_event_;
  base::WaitableEvent shutdown_event_;
};

}  // namespace elevated_tracing_service

#endif  // CHROME_WINDOWS_SERVICES_ELEVATED_TRACING_SERVICE_SESSION_REGISTRY_H_
