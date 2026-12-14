// Copyright 2026 The Crashpad Authors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "util/ios/memory_tagging.h"

#include <TargetConditionals.h>

#include <atomic>

#include "build/build_config.h"

#if defined(ARCH_CPU_ARM64) && TARGET_OS_IOS && \
    __has_include(<os/security_config.h>)
#include <os/security_config.h>
#define CRASHPAD_IOS_HAS_OS_SECURITY_CONFIG 1
#endif

namespace crashpad {
namespace internal {

namespace {

static_assert(std::atomic<bool>::is_always_lock_free);
constinit std::atomic<bool> g_force_mte_for_testing(false);

}  // namespace

ScopedForceMemoryTaggingForTesting::ScopedForceMemoryTaggingForTesting()
    : previous_(
          g_force_mte_for_testing.exchange(true, std::memory_order_relaxed)) {}

ScopedForceMemoryTaggingForTesting::~ScopedForceMemoryTaggingForTesting() {
  g_force_mte_for_testing.store(previous_, std::memory_order_relaxed);
}

bool IsHardwareMemoryTaggingEnabled() {
#if defined(CRASHPAD_IOS_HAS_OS_SECURITY_CONFIG)
  // Cache in a constant-initialized lock-free atomic so crash-time callers
  // avoid repeated `__builtin_available()` calls (which invoke
  // `_availability_version_check()` and `dispatch_once` on first use).
  static_assert(std::atomic<int>::is_always_lock_free);
  // -1 unset, 0 off, 1 on.
  constinit static std::atomic<int> cached_state(-1);
  int state = cached_state.load(std::memory_order_relaxed);
  if (state >= 0) {
    return state != 0;
  }

  bool enabled = false;
  if (__builtin_available(iOS 26, *)) {
    enabled = (os_security_config_get() & OS_SECURITY_CONFIG_MTE) != 0;
  }
  cached_state.store(enabled ? 1 : 0, std::memory_order_relaxed);
  return enabled;
#else
  return false;
#endif
}

bool IsMemoryTaggingEnabled() {
  if (g_force_mte_for_testing.load(std::memory_order_relaxed)) {
    return true;
  }
  return IsHardwareMemoryTaggingEnabled();
}

}  // namespace internal
}  // namespace crashpad
