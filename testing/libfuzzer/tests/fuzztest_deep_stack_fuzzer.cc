// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// A fuzz test that uses more than 128 KiB of stack on every input, which
// exceeds FuzzTest's default soft stack limit. The generated wrappers disable
// that limit in testing/test.gni, so the normal target passes while the control
// target that restores the 128 KiB limit crashes.

#include <stddef.h>

#include "base/compiler_specific.h"
#include "base/debug/alias.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"

namespace {

// NOINLINE gives each call its own stack frame. Calling Alias() afterward
// keeps the recursion out of tail position so the compiler can't turn it into
// a loop.
NOINLINE void Recurse(size_t depth) {
  if (depth == 0) {
    return;
  }
  Recurse(depth - 1);
  base::debug::Alias(nullptr);
}

void UsesDeepStack(int input) {
  // Each 64-bit frame is at least 16 bytes, so this uses over 156 KiB (about
  // 312 KiB under Centipede on Linux).
  static constexpr size_t kRecursionDepth = 10000;
  Recurse(kRecursionDepth);
}

}  // namespace

FUZZ_TEST(FuzzTestDeepStack, UsesDeepStack);
