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

#ifndef CRASHPAD_UTIL_IOS_MEMORY_TAGGING_H_
#define CRASHPAD_UTIL_IOS_MEMORY_TAGGING_H_

#include <stdint.h>

namespace crashpad {
namespace internal {

//! \brief Bitmask of the 4-bit ARM64 Memory Tagging Extension (MTE) logical
//!     address tag in bits 59 through 56.
constexpr uint64_t kMTETagMask = 0x0f00000000000000ULL;

//! \brief Bitmask of the remaining top-byte bits (63 through 60) above the
//!     4-bit MTE tag.
constexpr uint64_t kNonMTETopByteMask = 0xf000000000000000ULL;

//! \brief Returns `true` if ARM64 hardware Memory Tagging Extension (MTE) is
//!     enabled for the current process, ignoring any test-only override.
//!
//! Because MTE enablement is fixed for the lifetime of a process, the result is
//! cached in a lock-free atomic on first invocation. Call this once during
//! initialization (outside of a crash context) so subsequent calls during crash
//! handling perform only an atomic load and are async-signal-safe.
//!
//! Runs during crash once initialized.
bool IsHardwareMemoryTaggingEnabled();

//! \brief Returns `true` if ARM64 hardware Memory Tagging Extension (MTE) is
//!     enabled for the current process or forced on by
//!     `ScopedForceMemoryTaggingForTesting`.
//!
//! Runs during crash once initialized.
bool IsMemoryTaggingEnabled();

//! \brief Scoped test-only override that forces `IsMemoryTaggingEnabled()` to
//!     return `true` so non-MTE environments (such as the iOS Simulator) can
//!     exercise the `vm_remap` read and tag-stripping code paths.
class ScopedForceMemoryTaggingForTesting {
 public:
  ScopedForceMemoryTaggingForTesting();
  ScopedForceMemoryTaggingForTesting(
      const ScopedForceMemoryTaggingForTesting&) = delete;
  ScopedForceMemoryTaggingForTesting& operator=(
      const ScopedForceMemoryTaggingForTesting&) = delete;
  ~ScopedForceMemoryTaggingForTesting();

 private:
  bool previous_;
};

}  // namespace internal
}  // namespace crashpad

#endif  // CRASHPAD_UTIL_IOS_MEMORY_TAGGING_H_
