// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_CHROMEDRIVER_SESSION_ABORT_CONTROLLER_H_
#define CHROME_TEST_CHROMEDRIVER_SESSION_ABORT_CONTROLLER_H_

#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"

// Lets the command thread wake a command or event-polling task that blocks the
// session thread in SyncWebSocket::ReceiveNextMessage(). The command thread
// and the session thread share one instance for each session. All methods are
// thread-safe.
//
// The controller aborts the browser transport only if a command runs on the
// session thread. If the session thread is idle, the Quit command starts
// immediately and closes the browser gracefully through the open transport.
class SessionAbortController
    : public base::RefCountedThreadSafe<SessionAbortController> {
 public:
  SessionAbortController();

  SessionAbortController(const SessionAbortController&) = delete;
  SessionAbortController& operator=(const SessionAbortController&) = delete;

  // Sets the thread-safe callback that calls SyncWebSocket::Abort() of the
  // browser transport. The session thread calls this method after it connects
  // to the browser. The controller runs the callback one time at most.
  // If AbortRunningCommand() requested an abort before this call, the method
  // runs the callback immediately.
  void SetAbortTransportCallback(base::OnceClosure abort_transport);

  // Aborts the browser transport if a command runs on the session thread.
  // The command that waits for a CDP message then returns with the
  // kDisconnected status, and the session thread can run the Quit command.
  // If the transport does not exist yet (the command starts the browser), the
  // controller records the request and aborts the transport when
  // SetAbortTransportCallback() provides it.
  // Returns true if the method aborted the transport or recorded the request.
  bool AbortRunningCommand();

 private:
  friend class base::RefCountedThreadSafe<SessionAbortController>;
  // Only ScopedSessionCommand changes the counter of the running commands.
  // Thus each increment has exactly one decrement.
  friend class ScopedSessionCommand;

  ~SessionAbortController();

  // The session thread calls these methods around each session command.
  void OnCommandStarted();
  void OnCommandFinished();

  base::Lock lock_;
  base::OnceClosure abort_transport_ GUARDED_BY(lock_);
  int running_commands_ GUARDED_BY(lock_) = 0;
  bool is_aborted_ GUARDED_BY(lock_) = false;
};

// Marks a command as running in `controller` during its lifetime.
class ScopedSessionCommand {
 public:
  explicit ScopedSessionCommand(
      scoped_refptr<SessionAbortController> controller);

  ScopedSessionCommand(const ScopedSessionCommand&) = delete;
  ScopedSessionCommand& operator=(const ScopedSessionCommand&) = delete;

  ~ScopedSessionCommand();

 private:
  scoped_refptr<SessionAbortController> controller_;
};

#endif  // CHROME_TEST_CHROMEDRIVER_SESSION_ABORT_CONTROLLER_H_
