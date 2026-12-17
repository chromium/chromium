// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_TRANSPORT_RTC_TRANSPORT_TEST_HELPERS_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_TRANSPORT_RTC_TRANSPORT_TEST_HELPERS_H_

#include <memory>

#include "base/functional/function_ref.h"
#include "base/synchronization/waitable_event.h"

namespace blink {

class ExecutionContext;
class WorkerThreadForTest;

// Runs `task` on the RtcTransport network thread and waits for it to finish.
// Tasks that were posted to the network thread earlier have run by then.
void RunOnRtcTransportNetworkThread(base::FunctionRef<void()> task);

// Waits until all tasks that are currently queued on the RtcTransport network
// thread have run.
void FlushRtcTransportNetworkThread();

// Makes requests for the P2PSocketManager interface of `context` reach a fake
// that accepts every call and never creates a socket. Must be called on the
// thread of `context`.
void InstallFakeP2PSocketManager(ExecutionContext& context);

// Keeps the RtcTransport network thread from running tasks, so that a test can
// decide what happens between a task being posted to it and the task running.
// The network thread is shared by all tests in the process, so every test that
// blocks it must unblock it again.
class ScopedBlockedRtcTransportNetworkThread {
 public:
  // Returns once the network thread is blocked.
  ScopedBlockedRtcTransportNetworkThread();
  ScopedBlockedRtcTransportNetworkThread(
      const ScopedBlockedRtcTransportNetworkThread&) = delete;
  ScopedBlockedRtcTransportNetworkThread& operator=(
      const ScopedBlockedRtcTransportNetworkThread&) = delete;
  // Unblocks the network thread, if `UnblockAndFlush()` did not do so already.
  ~ScopedBlockedRtcTransportNetworkThread();

  // Lets the network thread run again and waits until it has run the tasks
  // that were queued while it was blocked.
  void UnblockAndFlush();

 private:
  base::WaitableEvent unblock_;
  bool blocked_ = true;
};

// A worker thread with its own global scope and Oilpan heap, for testing what
// happens when a worker is terminated.
class RtcTransportTestWorker {
 public:
  // Returns once the worker's global scope is ready. Its P2PSocketManager is
  // a fake, see `InstallFakeP2PSocketManager()`.
  RtcTransportTestWorker();
  RtcTransportTestWorker(const RtcTransportTestWorker&) = delete;
  RtcTransportTestWorker& operator=(const RtcTransportTestWorker&) = delete;
  // Terminates the worker, if `TerminateAndWait()` did not do so already.
  ~RtcTransportTestWorker();

  // Runs `task` on the worker thread, passing it the worker's global scope,
  // and waits for it to finish.
  void RunOnWorkerThread(base::FunctionRef<void(ExecutionContext&)> task);

  // Terminates the worker like `Worker.terminate()` does. When this returns,
  // the worker's context has been destroyed, its thread has exited and its
  // Oilpan heap is gone.
  void TerminateAndWait();

 private:
  class ReportingProxy;

  std::unique_ptr<ReportingProxy> reporting_proxy_;
  std::unique_ptr<WorkerThreadForTest> worker_thread_;
  bool terminated_ = false;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_TRANSPORT_RTC_TRANSPORT_TEST_HELPERS_H_
