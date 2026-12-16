// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/testing/shutdownable_single_thread_task_runner.h"

#include <atomic>
#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"

namespace blink {

ShutdownableSingleThreadTaskRunner::ShutdownableSingleThreadTaskRunner(
    scoped_refptr<base::SingleThreadTaskRunner> delegate)
    : delegate_(std::move(delegate)) {
  CHECK(delegate_);
}

ShutdownableSingleThreadTaskRunner::~ShutdownableSingleThreadTaskRunner() =
    default;

bool ShutdownableSingleThreadTaskRunner::PostDelayedTask(
    const base::Location& from_here,
    base::OnceClosure task,
    base::TimeDelta delay) {
  if (is_shut_down_.load(std::memory_order_acquire)) {
    return false;
  }
  return delegate_->PostDelayedTask(from_here, std::move(task), delay);
}

bool ShutdownableSingleThreadTaskRunner::PostNonNestableDelayedTask(
    const base::Location& from_here,
    base::OnceClosure task,
    base::TimeDelta delay) {
  if (is_shut_down_.load(std::memory_order_acquire)) {
    return false;
  }
  return delegate_->PostNonNestableDelayedTask(from_here, std::move(task),
                                               delay);
}

bool ShutdownableSingleThreadTaskRunner::BelongsToCurrentThread() const {
  return delegate_->BelongsToCurrentThread();
}

bool ShutdownableSingleThreadTaskRunner::RunsTasksInCurrentSequence() const {
  return delegate_->RunsTasksInCurrentSequence();
}

}  // namespace blink
