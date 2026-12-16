// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GIN_PUBLIC_CPPGC_H_
#define GIN_PUBLIC_CPPGC_H_

#include <type_traits>

#include "gin/buildflags.h"
#include "gin/gin_export.h"
#include "v8/include/cppgc/persistent.h"
#include "v8/include/cppgc/source-location.h"

// Avoid binary size overhead from capturing source locations when object names
// are disabled.
#if BUILDFLAG(VERBOSE_PERSISTENT)
#define GIN_CPPGC_LOCATION_FROM_HERE cppgc::SourceLocation::Current()
#else
#define GIN_CPPGC_LOCATION_FROM_HERE cppgc::SourceLocation()
#endif

namespace cppgc {
class AllocationSampler;
}  // namespace cppgc

namespace gin {

// A wrapper around `cppgc::InitializeProcess()` which helps to guarantee that
// cppgc is initialized only once when there are multiple users of cppgc in same
// process.
GIN_EXPORT void InitializeCppgcFromV8Platform();

// Calls `cppgc::ShutdownProcess()` only after being called as many times as
// `InitializeCppgcFromV8Platform()`. Helps to guarantee that cppgc is shutdown
// only after all users in the same process are done using it. Number of calls
// cannot exceed that of `InitializeCppgcFromV8Platform()`.
GIN_EXPORT void MaybeShutdownCppgc();

// Returns the `cppgc::AllocationSampler` bridging CppGC allocations to
// `base::PoissonAllocationSampler`, or nullptr if sampling is disabled.
GIN_EXPORT cppgc::AllocationSampler* GetCppGCAllocationSampler();

}  // namespace gin

namespace base {

template <typename T>
struct IsWeakReceiver;

template <typename T>
struct IsWeakReceiver<cppgc::WeakPersistent<T>> : std::true_type {};

template <typename>
struct MaybeValidTraits;

template <typename T>
struct MaybeValidTraits<cppgc::WeakPersistent<T>> {
  static constexpr bool MaybeValid(const cppgc::WeakPersistent<T>& p) {
    // Not necessarily called on `WeakPersistent<T>`'s owning thread, so the
    // only possible implementation is to assume it is still valid.
    return true;
  }
};

}  // namespace base

#endif  // GIN_PUBLIC_CPPGC_H_
