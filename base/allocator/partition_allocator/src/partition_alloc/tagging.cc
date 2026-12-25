// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "partition_alloc/tagging.h"

#include <stdint.h>

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/cpu.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_config.h"

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)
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

void ChangeMemoryTaggingModeForCurrentThread(TagViolationReportingMode m) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)
  if (!internal::base::CPU::GetInstanceNoAllocation().has_mte()) {
    return;
  }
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
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)
}

namespace internal {

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
constinit std::atomic<bool> g_mte_enabled{false};

#if PA_BUILDFLAG(IS_APPLE)
constinit std::atomic<size_t> g_dc_gva_block_size{0};

void InitializeDcGvaBlockSize() noexcept {
  if (g_dc_gva_block_size.load(std::memory_order_relaxed) != 0) {
    return;
  }
  if (!internal::base::CPU::GetInstanceNoAllocation().has_mte()) {
    return;
  }
  uint64_t dczid = 0;
  asm volatile("mrs %0, dczid_el0" : "=r"(dczid));
  // Bit 4 (DZP) == 0 permits EL0 execution of DC ZVA / DC GVA / DC GZVA.
  // Bits [3:0] (BS) encode block size as 4 << BS bytes (typically 64 bytes).
  // Require at least 64 bytes (shift >= 4) since ST2G already covers 32 bytes.
  if ((dczid & (uint64_t{1} << 4)) == 0) {
    const size_t shift = static_cast<size_t>(dczid & 0xfu);
    if (shift >= 4 && shift <= 9) {
      g_dc_gva_block_size.store(size_t{4} << shift, std::memory_order_relaxed);
    }
  }
}
#endif  // PA_BUILDFLAG(IS_APPLE)
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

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

TagViolationReportingMode GetMemoryTaggingModeForCurrentThread() {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && !PA_BUILDFLAG(IS_APPLE)
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    return TagViolationReportingMode::kUndefined;
  }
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
#elif PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)
  // Tag check faults are synchronous on Apple platforms. (With the
  // `checked-allocations.soft-mode` entitlement, XNU reports them instead of
  // terminating the process, but they are still detected synchronously.)
  return base::CPU::GetInstanceNoAllocation().has_mte()
             ? TagViolationReportingMode::kSynchronous
             : TagViolationReportingMode::kDisabled;
#else
  return TagViolationReportingMode::kUndefined;
#endif
}

}  // namespace internal

namespace tagging {

namespace internal {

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
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  if (internal::base::CPU::GetInstanceNoAllocation().has_mte()) [[unlikely]] {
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
