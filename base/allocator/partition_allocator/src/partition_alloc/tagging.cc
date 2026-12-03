// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "partition_alloc/tagging.h"

#include <stdint.h>

#include "partition_alloc/aarch64_support.h"
#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/cpu.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_config.h"

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
#include <arm_acle.h>
#endif

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)
#include <asm/hwcap.h>
#include <sys/auxv.h>
#include <sys/ifunc.h>
#include <sys/prctl.h>
#define PR_SET_TAGGED_ADDR_CTRL 55
#define PR_GET_TAGGED_ADDR_CTRL 56
#define PR_TAGGED_ADDR_ENABLE (1UL << 0)

#if PA_BUILDFLAG(IS_LINUX)
#include <linux/version.h>

// Linux headers already provide these since v5.10.
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
#define HAS_PR_MTE_MACROS
#endif
#endif

#ifndef HAS_PR_MTE_MACROS
#define PR_MTE_TCF_SHIFT 1
#define PR_MTE_TCF_NONE (0UL << PR_MTE_TCF_SHIFT)
#define PR_MTE_TCF_SYNC (1UL << PR_MTE_TCF_SHIFT)
#define PR_MTE_TCF_ASYNC (2UL << PR_MTE_TCF_SHIFT)
#define PR_MTE_TCF_MASK (3UL << PR_MTE_TCF_SHIFT)
#define PR_MTE_TAG_SHIFT 3
#define PR_MTE_TAG_MASK (0xffffUL << PR_MTE_TAG_SHIFT)
#define HWCAP2_MTE (1 << 18)
#endif
#endif

#if PA_BUILDFLAG(IS_ANDROID)
#include "partition_alloc/partition_alloc_base/files/file_path.h"
#include "partition_alloc/partition_alloc_base/native_library.h"
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
#include <malloc.h>
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
#endif  // PA_BUILDFLAG(IS_ANDROID)

namespace partition_alloc {

namespace {

void ChangeMemoryTaggingModeForCurrentThreadNoOp(TagViolationReportingMode) {}

// On Apple platforms, XNU enables MTE for the whole process at exec time, based
// on its entitlements, and tag checks are always synchronous. There is no
// per-thread control, nor indirect functions (ifuncs) in Mach-O, so the
// MTE-specific implementations below are selected at runtime instead.
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)
using ChangeMemoryTaggingModeForCurrentThreadInternalFn =
    void(TagViolationReportingMode);

void ChangeMemoryTaggingModeForCurrentThreadForMte(
    TagViolationReportingMode m) {
  const auto change_memory_tagging_mode = [](unsigned long prctl_mask) {
    const int status = prctl(PR_SET_TAGGED_ADDR_CTRL, prctl_mask, 0, 0, 0);
    PA_CHECK(status == 0);
  };

  if (m == TagViolationReportingMode::kSynchronous) {
    change_memory_tagging_mode(
        PR_TAGGED_ADDR_ENABLE | PR_MTE_TCF_SYNC |
        (tagging::kPrctlTagAllowList << PR_MTE_TAG_SHIFT));
  } else if (m == TagViolationReportingMode::kAsynchronous) {
    change_memory_tagging_mode(
        PR_TAGGED_ADDR_ENABLE | PR_MTE_TCF_ASYNC |
        (tagging::kPrctlTagAllowList << PR_MTE_TAG_SHIFT));
  } else {
    change_memory_tagging_mode(PR_TAGGED_ADDR_ENABLE | PR_MTE_TCF_NONE);
  }
}

extern "C" ChangeMemoryTaggingModeForCurrentThreadInternalFn*
ResolveChangeMemoryTaggingModeForCurrentThread(uint64_t hwcap,
                                               struct __ifunc_arg_t* hw) {
  return internal::IsMteEnabled(hwcap, hw)
             ? &ChangeMemoryTaggingModeForCurrentThreadForMte
             : &ChangeMemoryTaggingModeForCurrentThreadNoOp;
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)

}  // namespace

void ChangeMemoryTaggingModeForCurrentThread(TagViolationReportingMode m)
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)
    __attribute__((ifunc("ResolveChangeMemoryTaggingModeForCurrentThread")));
#else
{
  ChangeMemoryTaggingModeForCurrentThreadNoOp(m);
}
#endif

namespace internal {

#if PA_BUILDFLAG(IS_ANDROID)
bool ChangeMemoryTaggingModeForAllThreadsPerProcess(
    TagViolationReportingMode m) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  // In order to support Android NDK API level below 26, we need to call
  // mallopt via dynamic linker.
  // int mallopt(int param, int value);
  using MalloptSignature = int (*)(int, int);

  static MalloptSignature mallopt_fnptr = [] {
    base::FilePath module_path;
    base::NativeLibraryLoadError load_error;
    base::FilePath library_path = module_path.Append("libc.so");
    base::NativeLibrary library =
        base::LoadNativeLibrary(library_path, &load_error);
    PA_CHECK(library);
    void* func_ptr =
        base::GetFunctionPointerFromNativeLibrary(library, "mallopt");
    PA_CHECK(func_ptr);
    return reinterpret_cast<MalloptSignature>(func_ptr);
  }();

  int status = 0;
  if (m == TagViolationReportingMode::kSynchronous) {
    status = mallopt_fnptr(M_BIONIC_SET_HEAP_TAGGING_LEVEL,
                           M_HEAP_TAGGING_LEVEL_SYNC);
  } else if (m == TagViolationReportingMode::kAsynchronous) {
    status = mallopt_fnptr(M_BIONIC_SET_HEAP_TAGGING_LEVEL,
                           M_HEAP_TAGGING_LEVEL_ASYNC);
  } else {
    status = mallopt_fnptr(M_BIONIC_SET_HEAP_TAGGING_LEVEL,
                           M_HEAP_TAGGING_LEVEL_NONE);
  }
  return status != 0;
#else
  return false;
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
}
#endif  // PA_BUILDFLAG(IS_ANDROID)

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)
constinit std::atomic<int8_t> g_has_mte_for_apple{-1};

PA_NOINLINE bool ResolveHasMteForAppleSlow() noexcept {
  const bool has_mte = base::CPU::GetInstanceNoAllocation().has_mte();
  int8_t expected = -1;
  if (g_has_mte_for_apple.compare_exchange_strong(expected, has_mte ? 1 : 0,
                                                  std::memory_order_relaxed)) {
    return has_mte;
  }
  return expected != 0;
}

void DisableMemoryTaggingForApple() noexcept {
  g_has_mte_for_apple.store(0, std::memory_order_relaxed);
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)

namespace {

#if !(PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE))
TagViolationReportingMode GetMemoryTaggingModeForCurrentThreadNoMte() {
  return TagViolationReportingMode::kUndefined;
}
#endif  // !(PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE))

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)
using GetMemoryTaggingModeForCurrentThreadInternalFn =
    TagViolationReportingMode();

TagViolationReportingMode GetMemoryTaggingModeForCurrentThreadMte() {
  const int status = prctl(PR_GET_TAGGED_ADDR_CTRL, 0, 0, 0, 0);
  PA_CHECK(status >= 0);
  // Check for Asynchronous first because ASYNC on Android sets both
  // PR_MTE_TCF_ASYNC and PR_MTE_TCF_SYNC bits.
  if ((status & PR_TAGGED_ADDR_ENABLE) && (status & PR_MTE_TCF_ASYNC)) {
    return TagViolationReportingMode::kAsynchronous;
  }
  if ((status & PR_TAGGED_ADDR_ENABLE) && (status & PR_MTE_TCF_SYNC)) {
    return TagViolationReportingMode::kSynchronous;
  }
  return TagViolationReportingMode::kDisabled;
}

extern "C" GetMemoryTaggingModeForCurrentThreadInternalFn*
ResolveGetMemoryTaggingModeForCurrentThread(uint64_t hwcap,
                                            struct __ifunc_arg_t* hw) {
  return IsMteEnabled(hwcap, hw) ? &GetMemoryTaggingModeForCurrentThreadMte
                                 : &GetMemoryTaggingModeForCurrentThreadNoMte;
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)

}  // namespace

TagViolationReportingMode GetMemoryTaggingModeForCurrentThread()
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)
    __attribute__((ifunc("ResolveGetMemoryTaggingModeForCurrentThread")));
#elif PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)
{
  // Tag check faults are synchronous on Apple platforms. (With the
  // `checked-allocations.soft-mode` entitlement, XNU reports them instead of
  // terminating the process, but they are still detected synchronously.)
  return HasMteOnApple() ? TagViolationReportingMode::kSynchronous
                         : TagViolationReportingMode::kDisabled;
}
#else
  {
    return GetMemoryTaggingModeForCurrentThreadNoMte();
  }
#endif

}  // namespace internal

namespace tagging {

namespace internal {

namespace {

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
uint8_t ChooseRandomTagForMte(uint64_t mask) {
  // Always exclude tag 0 (reserved for untagged memory), even if the calling
  // thread has not configured `kPrctlTagAllowList` via `prctl` yet.
  void* tagged = __arm_mte_create_random_tag(static_cast<void*>(nullptr),
                                             mask | uint64_t{1});
  return ExtractTag(tagged);
}

uint8_t ChooseRandomTagNoOp(uint64_t) {
  return 0;
}

void* AssignTagToMemoryRangeForMte(uintptr_t addr, size_t sz, uint8_t tag) {
  PA_CHECK(CheckTagRegionParameters(addr, sz));
  PA_CHECK((tag & ~kMteTagValueMask) == 0);
  const uintptr_t tagged_addr = static_cast<uintptr_t>(
      MteTagSpec::Attach(addr, static_cast<uint8_t>(tag & kMteTagValueMask)));
  for (size_t i = 0; i < sz; i += kMemTagGranuleSize) {
    __arm_mte_set_tag(reinterpret_cast<void*>(tagged_addr + i));
  }
  return reinterpret_cast<void*>(tagged_addr);
}

void* AssignTagToMemoryRangeNoOp(uintptr_t addr, size_t sz, uint8_t tag) {
  PA_DCHECK(CheckTagRegionParameters(addr, sz));
  PA_DCHECK((tag & ~kMteTagValueMask) == 0);
  return reinterpret_cast<void*>(addr);
}

void* AssignRandomTagToMemoryRangeForMte(uintptr_t addr,
                                         size_t sz,
                                         uint64_t mask) {
  // Randomly tag a region (MTE-enabled systems only). The first 16-byte
  // granule is randomly tagged (always excluding tag 0, reserved for untagged
  // memory), and all granules in the region are assigned that initial tag via
  // `__arm_mte_set_tag`.
  PA_CHECK(CheckTagRegionParameters(addr, sz));
  const uintptr_t tagged_addr =
      reinterpret_cast<uintptr_t>(__arm_mte_create_random_tag(
          reinterpret_cast<void*>(addr), mask | uint64_t{1}));
  for (size_t i = 0; i < sz; i += kMemTagGranuleSize) {
    __arm_mte_set_tag(reinterpret_cast<void*>(tagged_addr + i));
  }
  return reinterpret_cast<void*>(tagged_addr);
}

void* AssignRandomTagToMemoryRangeNoOp(uintptr_t addr, size_t sz, uint64_t) {
  PA_DCHECK(CheckTagRegionParameters(addr, sz));
  return reinterpret_cast<void*>(addr);
}

void* RemaskVoidPtrForMte(void* ptr) {
  if (ptr) [[likely]] {
    // Can't look up the tag for a null ptr (segfaults).
    return __arm_mte_get_tag(ptr);
  }
  return nullptr;
}

void* RemaskVoidPtrNoOp(void* ptr) {
  return ptr;
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

}  // namespace

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)
uint8_t ChooseRandomTagInternal(uint64_t mask) {
  return ::partition_alloc::internal::HasMteOnApple()
             ? ChooseRandomTagForMte(mask)
             : ChooseRandomTagNoOp(mask);
}

void* AssignTagToMemoryRangeInternal(uintptr_t addr, size_t size, uint8_t tag) {
  return ::partition_alloc::internal::HasMteOnApple()
             ? AssignTagToMemoryRangeForMte(addr, size, tag)
             : AssignTagToMemoryRangeNoOp(addr, size, tag);
}

void* AssignRandomTagToMemoryRangeInternal(uintptr_t addr,
                                           size_t size,
                                           uint64_t mask) {
  return ::partition_alloc::internal::HasMteOnApple()
             ? AssignRandomTagToMemoryRangeForMte(addr, size, mask)
             : AssignRandomTagToMemoryRangeNoOp(addr, size, mask);
}

void* RemaskPointerInternal(void* ptr) {
  return ::partition_alloc::internal::HasMteOnApple() ? RemaskVoidPtrForMte(ptr)
                                                      : RemaskVoidPtrNoOp(ptr);
}
#elif PA_BUILDFLAG(HAS_MEMORY_TAGGING)
using ChooseRandomTagInternalFn = uint8_t(uint64_t mask);
using AssignTagToMemoryRangeInternalFn = void*(uintptr_t addr,
                                               size_t size,
                                               uint8_t tag);
using AssignRandomTagToMemoryRangeInternalFn = void*(uintptr_t addr,
                                                     size_t size,
                                                     uint64_t mask);
using RemaskPtrInternalFn = void*(void* ptr);

extern "C" ChooseRandomTagInternalFn* ResolveChooseRandomTag(
    uint64_t hwcap,
    struct __ifunc_arg_t* hw) {
  return ::partition_alloc::internal::IsMteEnabled(hwcap, hw)
             ? &ChooseRandomTagForMte
             : &ChooseRandomTagNoOp;
}

extern "C" AssignTagToMemoryRangeInternalFn* ResolveAssignTagToMemoryRange(
    uint64_t hwcap,
    struct __ifunc_arg_t* hw) {
  return ::partition_alloc::internal::IsMteEnabled(hwcap, hw)
             ? &AssignTagToMemoryRangeForMte
             : &AssignTagToMemoryRangeNoOp;
}

extern "C" AssignRandomTagToMemoryRangeInternalFn*
ResolveAssignRandomTagToMemoryRange(uint64_t hwcap, struct __ifunc_arg_t* hw) {
  return ::partition_alloc::internal::IsMteEnabled(hwcap, hw)
             ? &AssignRandomTagToMemoryRangeForMte
             : &AssignRandomTagToMemoryRangeNoOp;
}

extern "C" RemaskPtrInternalFn* ResolveRemaskPointer(uint64_t hwcap,
                                                     struct __ifunc_arg_t* hw) {
  return ::partition_alloc::internal::IsMteEnabled(hwcap, hw)
             ? &RemaskVoidPtrForMte
             : &RemaskVoidPtrNoOp;
}

uint8_t ChooseRandomTagInternal(uint64_t mask)
    __attribute__((ifunc("ResolveChooseRandomTag")));
void* AssignTagToMemoryRangeInternal(uintptr_t addr, size_t size, uint8_t tag)
    __attribute__((ifunc("ResolveAssignTagToMemoryRange")));
void* AssignRandomTagToMemoryRangeInternal(uintptr_t addr,
                                           size_t size,
                                           uint64_t mask)
    __attribute__((ifunc("ResolveAssignRandomTagToMemoryRange")));
void* RemaskPointerInternal(void* ptr)
    __attribute__((ifunc("ResolveRemaskPointer")));
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
namespace {
constinit thread_local size_t g_tag_load_count_for_dcheck = 0;
}  // namespace

void IncrementTagLoadCountForDcheck() {
  ++g_tag_load_count_for_dcheck;
}
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)

}  // namespace internal

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
void ResetTagLoadCountForTesting() {
  internal::g_tag_load_count_for_dcheck = 0;
}

size_t GetTagLoadCountForTesting() {
  return internal::g_tag_load_count_for_dcheck;
}
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)

}  // namespace tagging

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_ANDROID)
bool PermissiveMte::enabled_ = false;

// static
void PermissiveMte::SetEnabled(bool enabled) {
  PermissiveMte::enabled_ = enabled;
}

// static
bool PermissiveMte::IsEnabled() {
  return PermissiveMte::enabled_;
}

// static
bool PermissiveMte::HandleCrash(int signo,
                                siginfo_t* siginfo,
                                ucontext_t* context) {
  if (siginfo->si_signo == SIGSEGV &&
      (siginfo->si_code == SEGV_MTESERR || siginfo->si_code == SEGV_MTEAERR) &&
      PermissiveMte::enabled_) {
    // In MTE permissive mode, do not crash the process. Instead, disable MTE
    // and let the failing instruction be retried. The second time should
    // succeed (except if there is another non-MTE fault).
    internal::ChangeMemoryTaggingModeForAllThreadsPerProcess(
        partition_alloc::TagViolationReportingMode::kDisabled);
    return true;
  }
  return false;
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_ANDROID)

SuspendTagCheckingScope::SuspendTagCheckingScope() noexcept {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)
  const bool has_mte = internal::HasMteOnApple();
#elif PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  const bool has_mte = internal::base::CPU::GetInstanceNoAllocation().has_mte();
#endif
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  if (has_mte) [[unlikely]] {
    asm volatile(
        R"(
        .arch_extension memtag
        mrs %0, tco
        msr tco, #1
        )"
        : "=r"(previous_tco_));
  }
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
}

SuspendTagCheckingScope::~SuspendTagCheckingScope() {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  if (previous_tco_ != kUnsuspendedTco) [[unlikely]] {
    // Restore previous tco value.
    __asm__ __volatile__(
        R"(
        .arch_extension memtag
        msr tco, %0
        )"
        :
        : "r"(previous_tco_));
  }
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
}

}  // namespace partition_alloc
