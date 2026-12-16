// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_TESTING_SHUTDOWNABLE_SINGLE_THREAD_TASK_RUNNER_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_TESTING_SHUTDOWNABLE_SINGLE_THREAD_TASK_RUNNER_H_

#include <atomic>

#include "base/functional/callback_forward.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"

namespace blink {

// Test helper `SingleThreadTaskRunner` that delegates to another task runner
// until `Shutdown()` is called, after which all `Post*Task()` calls return
// false to simulate a detached frame's shut-down task queue.
//
// Thread safety: `Shutdown()` and `Post*Task()` may be called concurrently from
// different threads; `is_shut_down_` provides acquire/release synchronization.
class ShutdownableSingleThreadTaskRunner final
    : public base::SingleThreadTaskRunner {
 public:
  explicit ShutdownableSingleThreadTaskRunner(
      scoped_refptr<base::SingleThreadTaskRunner> delegate);

  void Shutdown() { is_shut_down_.store(true, std::memory_order_release); }

  // base::SingleThreadTaskRunner:
  bool PostDelayedTask(const base::Location& from_here,
                       base::OnceClosure task,
                       base::TimeDelta delay) override;
  bool PostNonNestableDelayedTask(const base::Location& from_here,
                                  base::OnceClosure task,
                                  base::TimeDelta delay) override;
  bool BelongsToCurrentThread() const override;
  bool RunsTasksInCurrentSequence() const override;

 private:
  ~ShutdownableSingleThreadTaskRunner() override;

  const scoped_refptr<base::SingleThreadTaskRunner> delegate_;
  std::atomic<bool> is_shut_down_{false};
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_TESTING_SHUTDOWNABLE_SINGLE_THREAD_TASK_RUNNER_H_
