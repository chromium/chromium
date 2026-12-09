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

#ifndef CRASHPAD_TEST_IOS_MEMORY_TAGGING_TEST_UTIL_H_
#define CRASHPAD_TEST_IOS_MEMORY_TAGGING_TEST_UTIL_H_

#include <mach/mach.h>

#include "base/check_op.h"
#include "build/build_config.h"

namespace crashpad {
namespace test {

#if defined(ARCH_CPU_ARM64) && defined(VM_FLAGS_MTE)
//! \brief Sets the ARM64 MTE allocation tag for the 16-byte granule at \a addr
//!     using the tag encoded in bits [59:56] of \a addr.
__attribute__((target("memtag"))) inline void SetMemoryTagForTesting(
    vm_address_t addr) {
  DCHECK_EQ(addr & 0xf, 0u);
  asm volatile("stg %0, [%0]" : : "r"(addr) : "memory");
}
#endif

}  // namespace test
}  // namespace crashpad

#endif  // CRASHPAD_TEST_IOS_MEMORY_TAGGING_TEST_UTIL_H_
