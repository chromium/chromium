// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_BROKER_INIT_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_BROKER_INIT_H_

#include <optional>

#include "base/containers/circular_deque.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/timer/elapsed_timer.h"
#include "services/on_device_model/public/cpp/capabilities.h"

namespace optimization_guide {

// Queues tasks that depend on initial broker setup until initialization
// completes, then runs queued and subsequent tasks with the device's
// `Capabilities`.
class BrokerInit final {
 public:
  using TaskCallback =
      base::OnceCallback<void(const on_device_model::Capabilities&)>;

  BrokerInit();
  ~BrokerInit();

  BrokerInit(const BrokerInit&) = delete;
  BrokerInit& operator=(const BrokerInit&) = delete;

  bool is_complete() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return capabilities_.has_value();
  }

  // Runs `task` immediately if initialization has completed and no queued tasks
  // remain pending, or queues it to run asynchronously in FIFO order once
  // `Complete()` flushes queued tasks.
  void QueueTask(TaskCallback task);

  // Like `QueueTask()`, and also records consumer wait latency on the first
  // consumer task once initialization completes (or 0 ms if initialization has
  // already completed).
  void QueueConsumerTask(TaskCallback task);

  // Marks initialization complete with `capabilities` and posts a task on the
  // current sequenced task runner to run any queued tasks asynchronously,
  // avoiding re-entrancy into the caller. Subsequent calls are a no-op.
  void Complete(on_device_model::Capabilities capabilities);

 private:
  void FlushTasks();

  SEQUENCE_CHECKER(sequence_checker_);

  // The device's capabilities once initialization has completed; being set
  // implies initialization is complete.
  std::optional<on_device_model::Capabilities> capabilities_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::circular_deque<TaskCallback> tasks_
      GUARDED_BY_CONTEXT(sequence_checker_);
  bool flush_scheduled_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  std::optional<base::ElapsedTimer> consumer_wait_timer_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::WeakPtrFactory<BrokerInit> weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_BROKER_INIT_H_
