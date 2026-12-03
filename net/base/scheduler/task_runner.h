// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_BASE_SCHEDULER_TASK_RUNNER_H_
#define NET_BASE_SCHEDULER_TASK_RUNNER_H_

#include <array>

#include "base/memory/scoped_refptr.h"
#include "net/base/net_export.h"
#include "net/base/request_priority.h"

namespace base {
class SingleThreadTaskRunner;
}

namespace net {

// Returns true if the current thread has a NetTaskScheduler active.
// Callers that may run outside the network thread (e.g., on browser threads or
// ThreadPool SequencedTaskRunners) should check this before calling
// `net::GetTaskRunner()`.
NET_EXPORT bool IsOnNetTaskSchedulerThread();

// Retrieves a SingleThreadTaskRunner suitable for the given `priority`.
//
// This function allows different parts of the //net stack to obtain task
// runners that are integrated with the network service's scheduling mechanism
// (or other embedder's scheduling). For `RequestPriority::HIGHEST`, this may
// return a special high-priority task runner if one has been configured (e.g.,
// by the NetworkServiceTaskScheduler). When the scheduler is active, this must
// only be called on the NetTaskScheduler thread (enforced via CHECK). If no
// special runner is configured, it falls back to
// `base::SingleThreadTaskRunner::GetCurrentDefault()`.
NET_EXPORT const scoped_refptr<base::SingleThreadTaskRunner>& GetTaskRunner(
    RequestPriority priority);

namespace internal {

// A struct holding global task runner instances that can be set by an
// embedder (like the network service scheduler). This allows `GetTaskRunner`
// to return specialized runners.
struct NET_EXPORT TaskRunnerGlobals {
  TaskRunnerGlobals();
  ~TaskRunnerGlobals();

  // Task runners for each `net::RequestPriority` level.
  // This is set by the embedder (e.g., NetworkServiceTaskScheduler).
  std::array<scoped_refptr<base::SingleThreadTaskRunner>, NUM_PRIORITIES>
      task_runners;
};

NET_EXPORT TaskRunnerGlobals& GetTaskRunnerGlobals();

NET_EXPORT void SetIsNetTaskSchedulerThread(bool is_scheduler_thread);

}  // namespace internal

}  // namespace net

#endif  // NET_BASE_SCHEDULER_TASK_RUNNER_H_
