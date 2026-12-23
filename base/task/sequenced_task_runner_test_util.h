// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_TASK_SEQUENCED_TASK_RUNNER_TEST_UTIL_H_
#define BASE_TASK_SEQUENCED_TASK_RUNNER_TEST_UTIL_H_

#include "base/memory/raw_ref.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"

namespace base::task::test {

// Class for testing ScopedRefPtr. It holds a reference to a boolean, which it
// flips when the class is destroyed.
class TestRefCounted : public base::RefCounted<TestRefCounted> {
 public:
  // Store a pointer to a bool that lives on the test stack.
  explicit TestRefCounted(bool* destroyed_flag);

 private:
  friend class base::RefCounted<TestRefCounted>;

  ~TestRefCounted();

  const raw_ref<bool> destroyed_flag_;
};

// Create a new ref counted object and return a pointer which is suitable for
// wrapping in a rust ScopedRefPtr.
TestRefCounted* CreateTestRefCounted(bool* destroyed_flag);

}  // namespace base::task::test

#endif  // BASE_TASK_SEQUENCED_TASK_RUNNER_TEST_UTIL_H_
