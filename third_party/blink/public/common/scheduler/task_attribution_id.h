// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_SCHEDULER_TASK_ATTRIBUTION_ID_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_SCHEDULER_TASK_ATTRIBUTION_ID_H_

#include <stdint.h>

#include <atomic>
#include <compare>
#include <limits>

#include "base/check.h"

namespace blink::scheduler {

using TaskAttributionIdType = uint64_t;

// TaskAttributionId represents the ID of a task scope, encompassing a task and
// its continuations. It enables comparison and incrementation operations on it,
// while abstracting the underlying value from callers.
class TaskAttributionId {
 public:
  // Reserve 0 and values above int64_t::max() so IDs never collide with
  // HashTraits empty/deleted sentinels (0 and UINT64_MAX), stay non-negative
  // in signed 64-bit tracing fields, and leave a large guard band against wrap.
  static constexpr TaskAttributionIdType kMaxValidId =
      std::numeric_limits<int64_t>::max();

  static constexpr bool IsValidValue(TaskAttributionIdType value) {
    return value > 0 && value <= kMaxValidId;
  }

  TaskAttributionId() = default;
  explicit TaskAttributionId(TaskAttributionIdType value) : value_(value) {}
  TaskAttributionId(const TaskAttributionId&) = default;
  TaskAttributionId& operator=(const TaskAttributionId&) = default;
  TaskAttributionIdType value() const { return value_; }
  bool IsValid() const { return IsValidValue(value_); }

  bool operator==(const TaskAttributionId& id) const {
    return value_ == id.value_;
  }
  std::strong_ordering operator<=>(const TaskAttributionId& id) const {
    return value_ <=> id.value_;
  }

  static TaskAttributionId NextId() {
    static std::atomic<TaskAttributionIdType> next_id(1);
    TaskAttributionIdType id = next_id.fetch_add(1, std::memory_order_relaxed);
    CHECK(IsValidValue(id));
    return TaskAttributionId(id);
  }

 private:
  TaskAttributionIdType value_ = {0};
};

}  // namespace blink::scheduler

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_SCHEDULER_TASK_ATTRIBUTION_ID_H_
