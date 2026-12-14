// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/memory_coordinator/test_memory_consumer_registry.h"

#include <algorithm>

#include "base/check.h"
#include "base/check_op.h"
#include "base/memory_coordinator/memory_consumer.h"
#include "base/task/single_thread_task_runner.h"

namespace base {

TestMemoryConsumerRegistry::TestMemoryConsumerRegistry() {
  MemoryConsumerRegistry::SetForCurrentThread(this);
}

TestMemoryConsumerRegistry::~TestMemoryConsumerRegistry() {
  NotifyDestruction();
  MemoryConsumerRegistry::SetForCurrentThread(nullptr);

  CHECK(memory_consumers_.empty());
}

void TestMemoryConsumerRegistry::OnMemoryConsumerAdded(
    uint32_t consumer_id,
    std::string_view consumer_name,
    MemoryConsumerTraits traits,
    MemoryConsumer* consumer) {
  CHECK(!memory_consumers_.HasObserver(consumer));
  memory_consumers_.AddObserver(consumer);
  size_++;

  // The consumer's callbacks are suppressed during registration, so this only
  // initializes its `memory_limit()`.
  if (current_memory_limit_ != MemoryLimit::Default()) {
    MemoryConsumerRegistry::NotifyUpdateMemoryLimit(consumer,
                                                    current_memory_limit_);
  }
}

void TestMemoryConsumerRegistry::OnMemoryConsumerRemoved(
    uint32_t consumer_id,
    MemoryConsumer* consumer) {
  CHECK(memory_consumers_.HasObserver(consumer));
  memory_consumers_.RemoveObserver(consumer);
  size_--;
}

void TestMemoryConsumerRegistry::NotifyUpdateMemoryLimit(
    MemoryLimit memory_limit) {
  current_memory_limit_ = memory_limit;
  for (MemoryConsumer& consumer : memory_consumers_) {
    MemoryConsumerRegistry::NotifyUpdateMemoryLimit(&consumer, memory_limit);
  }
}

void TestMemoryConsumerRegistry::NotifyReleaseMemory() {
  for (MemoryConsumer& consumer : memory_consumers_) {
    MemoryConsumerRegistry::NotifyReleaseMemory(&consumer);
  }
}

void TestMemoryConsumerRegistry::NotifyUpdateMemoryLimitAndRelease(
    MemoryLimit memory_limit) {
  NotifyUpdateMemoryLimit(memory_limit);
  NotifyReleaseMemory();
}

void TestMemoryConsumerRegistry::NotifyUpdateMemoryLimitAsync(
    MemoryLimit memory_limit,
    OnceClosure on_notification_sent_callback) {
  auto main_thread_task_runner =
      SingleThreadTaskRunner::TryGetMainThreadDefault();
  CHECK(main_thread_task_runner);
  main_thread_task_runner->PostTaskAndReply(
      FROM_HERE,
      BindOnce(&TestMemoryConsumerRegistry::NotifyUpdateMemoryLimit,
               weak_ptr_factory_.GetWeakPtr(), memory_limit),
      std::move(on_notification_sent_callback));
}

void TestMemoryConsumerRegistry::NotifyReleaseMemoryAsync(
    OnceClosure on_notification_sent_callback) {
  auto main_thread_task_runner =
      SingleThreadTaskRunner::TryGetMainThreadDefault();
  CHECK(main_thread_task_runner);
  main_thread_task_runner->PostTaskAndReply(
      FROM_HERE,
      BindOnce(&TestMemoryConsumerRegistry::NotifyReleaseMemory,
               weak_ptr_factory_.GetWeakPtr()),
      std::move(on_notification_sent_callback));
}

void TestMemoryConsumerRegistry::NotifyUpdateMemoryLimitAndReleaseAsync(
    MemoryLimit memory_limit,
    OnceClosure on_notification_sent_callback) {
  auto main_thread_task_runner =
      SingleThreadTaskRunner::TryGetMainThreadDefault();
  CHECK(main_thread_task_runner);
  main_thread_task_runner->PostTaskAndReply(
      FROM_HERE,
      BindOnce(&TestMemoryConsumerRegistry::NotifyUpdateMemoryLimitAndRelease,
               weak_ptr_factory_.GetWeakPtr(), memory_limit),
      std::move(on_notification_sent_callback));
}

}  // namespace base
