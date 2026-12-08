// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_GOOGLETEST_CUSTOM_GTEST_INTERNAL_CUSTOM_STACK_TRACE_SUPPRESSION_H_
#define THIRD_PARTY_GOOGLETEST_CUSTOM_GTEST_INTERNAL_CUSTOM_STACK_TRACE_SUPPRESSION_H_

namespace testing::internal {

// RAII guard that suppresses Chromium's custom GoogleTest StackTraceGetter from
// capturing and symbolizing stack traces while in scope. Supports nesting and
// is thread-safe: when `all_threads` is false, suppression only applies to the
// current thread; when true, it applies to all threads.
class [[nodiscard]] ScopedSuppressGTestStackTraces {
 public:
  explicit ScopedSuppressGTestStackTraces(bool all_threads = false);
  ~ScopedSuppressGTestStackTraces();

  ScopedSuppressGTestStackTraces(const ScopedSuppressGTestStackTraces&) =
      delete;
  ScopedSuppressGTestStackTraces& operator=(
      const ScopedSuppressGTestStackTraces&) = delete;

 private:
  const bool all_threads_;
};

// Returns true if GoogleTest stack trace capture is currently suppressed for
// the calling thread.
bool IsGTestStackTraceSuppressedForCurrentThread();

}  // namespace testing::internal

#endif  // THIRD_PARTY_GOOGLETEST_CUSTOM_GTEST_INTERNAL_CUSTOM_STACK_TRACE_SUPPRESSION_H_
