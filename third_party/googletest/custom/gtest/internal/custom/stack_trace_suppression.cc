// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/googletest/custom/gtest/internal/custom/stack_trace_suppression.h"

#include <atomic>

namespace testing::internal {

namespace {

// Nesting depth of stack trace suppression for the current thread.
thread_local int g_per_thread_suppression_depth = 0;

// Nesting depth of stack trace suppression across all threads. Relaxed atomic
// operations suffice because this is a standalone counter that does not publish
// or guard any non-atomic state; cross-thread test synchronization provides any
// required happens-before ordering.
std::atomic<int> g_all_threads_suppression_depth{0};

}  // namespace

ScopedSuppressGTestStackTraces::ScopedSuppressGTestStackTraces(bool all_threads)
    : all_threads_(all_threads) {
  if (all_threads_) {
    g_all_threads_suppression_depth.fetch_add(1, std::memory_order_relaxed);
  } else {
    ++g_per_thread_suppression_depth;
  }
}

ScopedSuppressGTestStackTraces::~ScopedSuppressGTestStackTraces() {
  if (all_threads_) {
    g_all_threads_suppression_depth.fetch_sub(1, std::memory_order_relaxed);
  } else {
    --g_per_thread_suppression_depth;
  }
}

bool IsGTestStackTraceSuppressedForCurrentThread() {
  return g_per_thread_suppression_depth > 0 ||
         g_all_threads_suppression_depth.load(std::memory_order_relaxed) > 0;
}

}  // namespace testing::internal
