// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gl/linux/linux_shader_compiler_hardener.h"

#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/bit_cast.h"
#include "base/bits.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/debug/crash_logging.h"
#include "base/feature_list.h"
#include "base/immediate_crash.h"
#include "base/logging.h"
#include "base/memory/page_size.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/memory/stack_allocated.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/process/memory.h"
#include "base/rand_util.h"
#include "base/strings/stringprintf.h"
#include "partition_alloc/buildflags.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/shader_compiler_hardening.h"

#if PA_BUILDFLAG(USE_ALLOCATOR_SHIM) && PA_BUILDFLAG(USE_PARTITION_ALLOC) && \
    !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
#define LINUX_SHADER_HARDENER_SUPPORTED 1
#include "partition_alloc/partition_address_space.h"
#include "partition_alloc/partition_alloc.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/shim/allocator_dispatch.h"
#include "partition_alloc/shim/allocator_shim.h"
#include "partition_alloc/tagging.h"
#else
#define LINUX_SHADER_HARDENER_SUPPORTED 0
#endif

namespace gl {

namespace {

// Per-thread classification values stored in `g_thread_slots`.
constexpr int8_t kThreadUnknown = 0;
constexpr int8_t kThreadChrome = -1;
constexpr int8_t kThreadDriverWorker = 1;
constexpr int8_t kThreadDedicatedShader = 2;

// Recorded to GPU.Linux.ShaderCompilerHardener.InitResult once at GPU startup.
// LINT.IfChange(LinuxShaderCompilerHardenerInitResult)
enum class LinuxShaderCompilerHardenerInitResult {
  kEnabled = 0,
  kDisabledByFeature = 1,
  kSkippedSoftwareRenderer = 2,
  kSkippedUnsupportedBuild = 3,
  kInitFailed = 4,
  kMaxValue = kInitFailed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/gpu/enums.xml:LinuxShaderCompilerHardenerInitResult)

// Recorded to GPU.Linux.ShaderCompilerHardener.CompilePoolUsage on each
// top-level compile scope exit.
// LINT.IfChange(LinuxShaderCompilerHardenerCompilePoolUsage)
enum class LinuxShaderCompilerHardenerCompilePoolUsage {
  kGuardedPoolOnly = 0,
  kGuardedPoolOverflowed = 1,
  kMaxValue = kGuardedPoolOverflowed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/gpu/enums.xml:LinuxShaderCompilerHardenerCompilePoolUsage)

int8_t ClassifyThreadName(std::string_view name, bool is_gpu_main_thread) {
  if (name.empty()) {
    return is_gpu_main_thread ? kThreadChrome : kThreadUnknown;
  }

  // Dedicated GPU driver shader compiler threads (e.g. Mesa util_queue
  // `radeonsi:sh0`, `iris:sh0`, `zink_comp0`, etc.): always harden because
  // async shader compilation runs on them after glLinkProgram returns.
  if (name.find(":sh") != std::string_view::npos ||
      name.starts_with("zink_sh") || name.starts_with("zink_comp") ||
      name.starts_with("mesa_sh") || name.starts_with("shader") ||
      name.starts_with("glsl")) {
    return kThreadDedicatedShader;
  }

  // Child threads created via pthread_create() inherit "CrGpuMain" until they
  // call pthread_setname_np(). Only treat as Chrome infra on the true main TID.
  if (name == "CrGpuMain") {
    return is_gpu_main_thread ? kThreadChrome : kThreadUnknown;
  }

  // Chromium GPU-process infrastructure threads: harden only inside an explicit
  // ScopedLinuxShaderCompileGuard.
  if (name.starts_with("Chrome_") || name.starts_with("ThreadPool") ||
      name.starts_with("GpuWatchdog") || name.starts_with("VizCompositor") ||
      name.starts_with("Compositor") || name.starts_with("GpuMemoryThread") ||
      name.starts_with("SignalSender") || name.starts_with("MemoryInfra") ||
      name.starts_with("HangWatcher") || name.starts_with("Perfetto") ||
      name.starts_with("Tracing") || name.starts_with("Media") ||
      name.starts_with("Video") || name.starts_with("Mojo") ||
      name.starts_with("inotify")) {
    return kThreadChrome;
  }

  // Any other thread (Mesa glthread, gallium_drv, Vulkan driver workers, etc.)
  // is hardened while any compile scope is active in the process.
  return kThreadDriverWorker;
}

#if LINUX_SHADER_HARDENER_SUPPORTED

constexpr unsigned long kPrSetVma =
#if defined(PR_SET_VMA)
    PR_SET_VMA;
#else
    0x53564d41UL;
#endif

constexpr unsigned long kPrSetVmaAnonName =
#if defined(PR_SET_VMA_ANON_NAME)
    PR_SET_VMA_ANON_NAME;
#else
    0UL;
#endif

constexpr uint8_t kQuarantinePoisonByte = 0xFE;
constexpr uint8_t kGuardedCanaryByte = 0xA5;

constexpr size_t kLeadingGuardedCanaryBytes = 64u;
constexpr size_t kMaxSingleAllocationBytes = 256u * 1024u * 1024u;
// Supports alignments up to 256 KiB (covering 2x page size even on 64 KiB page
// ARM64 Linux kernels while staying below PartitionAlloc's aligned-alloc limit
// across all supported Linux architectures).
constexpr size_t kMaxHardenedAlignment = 256u * 1024u;
constexpr size_t kDefaultMaxMapCount = 65530u;

// Pre-allocated Crashpad crash keys used to identify hardened GPU processes and
// classify software-detected violations in crash/ without installing an
// in-process SIGSEGV/SIGBUS handler (hardware guard-page faults rely on
// Crashpad's native minidump address/registers plus `pools` below; out-of-band
// Crashpad attribution like GWP-ASan can be added in a follow-up).
//
// - "shader-compiler-hardener": Set once at init to "linux:guarded_pages".
// - "shader-compiler-hardener-pools": Set once at init to the immutable guard
//     arena bounds "S:0x<start>-0x<end> M:0x<start>-0x<end>
//     L:0x<start>-0x<end>" so crash/ triage can match faulting addresses
//     against guard-page arenas.
// - "shader-compiler-violation": Cleared at init; set synchronously before
//     ImmediateCrash() in software trap functions to one of: "double_free",
//     "invalid_free", "underflow_canary_corrupt", "trailing_canary_corrupt",
//     or "quarantine_uaf_write".
struct HardenerCrashKeys {
  RAW_PTR_EXCLUSION base::debug::CrashKeyString* mode = nullptr;
  RAW_PTR_EXCLUSION base::debug::CrashKeyString* pools = nullptr;
  RAW_PTR_EXCLUSION base::debug::CrashKeyString* violation = nullptr;
};

constinit HardenerCrashKeys g_crash_keys;

void EnsureCrashKeysAllocated() {
  if (g_crash_keys.mode) {
    return;
  }
  g_crash_keys.mode = base::debug::AllocateCrashKeyString(
      "shader-compiler-hardener", base::debug::CrashKeySize::Size32);
  g_crash_keys.pools = base::debug::AllocateCrashKeyString(
      "shader-compiler-hardener-pools", base::debug::CrashKeySize::Size256);
  g_crash_keys.violation = base::debug::AllocateCrashKeyString(
      "shader-compiler-violation", base::debug::CrashKeySize::Size64);
}

// Dedicated NOINLINE traps so Crashpad assigns distinct Magic Signatures and
// populates `shader-compiler-violation` for software-detected violations.
NOINLINE [[noreturn]] void ShaderCompilerHardenerDoubleFreeTrap() {
  base::debug::SetCrashKeyString(g_crash_keys.violation, "double_free");
  base::ImmediateCrash();
}

NOINLINE [[noreturn]] void ShaderCompilerHardenerInvalidFreeTrap() {
  base::debug::SetCrashKeyString(g_crash_keys.violation, "invalid_free");
  base::ImmediateCrash();
}

NOINLINE [[noreturn]] void ShaderCompilerHardenerUnderflowCanaryTrap() {
  base::debug::SetCrashKeyString(g_crash_keys.violation,
                                 "underflow_canary_corrupt");
  base::ImmediateCrash();
}

NOINLINE [[noreturn]] void ShaderCompilerHardenerTrailingCanaryTrap() {
  base::debug::SetCrashKeyString(g_crash_keys.violation,
                                 "trailing_canary_corrupt");
  base::ImmediateCrash();
}

NOINLINE [[noreturn]] void ShaderCompilerHardenerUseAfterFreeWriteTrap() {
  base::debug::SetCrashKeyString(g_crash_keys.violation,
                                 "quarantine_uaf_write");
  base::ImmediateCrash();
}

enum class ByteCheckViolation {
  kUnderflowCanary,
  kTrailingCanary,
  kQuarantineUafWrite,
};

void VerifyAllBytesEqual(base::span<const uint8_t> bytes,
                         uint8_t expected,
                         ByteCheckViolation violation) {
  for (uint8_t byte : bytes) {
    if (byte != expected) {
      switch (violation) {
        case ByteCheckViolation::kUnderflowCanary:
          ShaderCompilerHardenerUnderflowCanaryTrap();
        case ByteCheckViolation::kTrailingCanary:
          ShaderCompilerHardenerTrailingCanaryTrap();
        case ByteCheckViolation::kQuarantineUafWrite:
          ShaderCompilerHardenerUseAfterFreeWriteTrap();
      }
    }
  }
}

// Re-entrancy-free mutex avoiding Chromium lock-tracking allocations inside
// allocator_shim hooks.
class ScopedPthreadLock {
  STACK_ALLOCATED();

 public:
  explicit ScopedPthreadLock(pthread_mutex_t* mutex) : mutex_(mutex) {
    pthread_mutex_lock(mutex_);
  }
  ScopedPthreadLock(const ScopedPthreadLock&) = delete;
  ScopedPthreadLock& operator=(const ScopedPthreadLock&) = delete;
  ~ScopedPthreadLock() { pthread_mutex_unlock(mutex_); }

 private:
  RAW_PTR_EXCLUSION pthread_mutex_t* const mutex_;
};

std::optional<size_t> ReadKernelMaxMapCount() {
  int fd = open("/proc/sys/vm/max_map_count", O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return std::nullopt;
  }
  std::array<char, 64> buf = {};
  ssize_t n = read(fd, buf.data(), buf.size() - 1u);
  close(fd);
  if (n <= 0) {
    return std::nullopt;
  }
  size_t val = 0u;
  for (size_t i = 0u; i < static_cast<size_t>(n); ++i) {
    const char c = buf[i];
    if (c < '0' || c > '9') {
      break;
    }
    val = val * 10u + static_cast<size_t>(c - '0');
    if (val > 100000000u) {
      return 100000000u;
    }
  }
  return val > 0u ? std::optional<size_t>(val) : std::nullopt;
}

void* MmapAllocRaw(size_t size) {
  const size_t mapped = base::bits::AlignUp<size_t>(size, base::GetPageSize());
  void* mem = mmap(nullptr, mapped, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  return (mem == MAP_FAILED) ? nullptr : mem;
}

template <typename T>
void MmapDelete(T* obj) {
  if (!obj) {
    return;
  }
  const size_t mapped =
      base::bits::AlignUp<size_t>(sizeof(T), base::GetPageSize());
  obj->~T();
  munmap(obj, mapped);
}

#endif  // LINUX_SHADER_HARDENER_SUPPORTED

}  // namespace

#if LINUX_SHADER_HARDENER_SUPPORTED

GuardedPageAllocator::MmapBuffer::~MmapBuffer() {
  Reset();
}

bool GuardedPageAllocator::MmapBuffer::Init(size_t count,
                                            size_t elem_size,
                                            size_t page_size,
                                            const char* vma_name) {
  Reset();
  if (count == 0u || elem_size == 0u) {
    return false;
  }
  base::CheckedNumeric<size_t> bytes_checked = count;
  bytes_checked *= elem_size;
  if (!bytes_checked.IsValid()) {
    return false;
  }
  const size_t mapped =
      base::bits::AlignUp<size_t>(bytes_checked.ValueOrDie(), page_size);
  void* mem = mmap(nullptr, mapped, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mem == MAP_FAILED) {
    return false;
  }
  if (vma_name) {
    prctl(kPrSetVma, kPrSetVmaAnonName, mem, mapped, vma_name);
  }
  data_ = mem;
  count_ = count;
  mapped_bytes_ = mapped;
  return true;
}

void GuardedPageAllocator::MmapBuffer::Reset() {
  if (data_) {
    munmap(data_, mapped_bytes_);
    data_ = nullptr;
    count_ = 0u;
    mapped_bytes_ = 0u;
  }
}

GuardedPageAllocator::PartitionOverflowPool::PartitionOverflowPool() = default;
GuardedPageAllocator::PartitionOverflowPool::~PartitionOverflowPool() = default;

void GuardedPageAllocator::PartitionOverflowPool::Init() {
  static constexpr size_t kOverflowQuarantineCapacityBytes =
      16u * 1024u * 1024u;
  partition_alloc::PartitionOptions opts;
  opts.thread_cache = partition_alloc::PartitionOptions::kDisabled;
  opts.use_cookie_if_supported = partition_alloc::PartitionOptions::kEnabled;
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  // Enable BackupRefPtr so `InSlotMetadata::ReleaseFromAllocator()` catches
  // double-frees immediately even while a slot sits in SchedulerLoopQuarantine.
  opts.backup_ref_ptr = partition_alloc::PartitionOptions::kEnabled;
#else
  opts.backup_ref_ptr = partition_alloc::PartitionOptions::kDisabled;
#endif
  opts.eventually_zero_freed_memory =
      partition_alloc::PartitionOptions::kDisabled;
  opts.memory_tagging.enabled = partition_alloc::PartitionOptions::kDisabled;
  opts.scheduler_loop_quarantine_global_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_global_config.branch_capacity_in_bytes =
      kOverflowQuarantineCapacityBytes;
  allocator_.init(opts);
}

bool GuardedPageAllocator::PartitionOverflowPool::EverUsed() const {
  return ever_used_.load(std::memory_order_acquire);
}

bool GuardedPageAllocator::PartitionOverflowPool::PointerIsMine(
    void* ptr) const {
  // Fast-path skip when zero overflow allocations are live so normal GPU
  // process frees do not permanently pay `GetRootFromAddress()` after a
  // single transient shader overflow. Any double-free while `live_allocs_` is
  // 0 falls through to PartitionAlloc's `FreeInUnknownRoot`.
  if (!ptr || live_allocs_.load(std::memory_order_acquire) == 0u) {
    return false;
  }
  const partition_alloc::tagging::UntaggedAddr untagged =
      partition_alloc::tagging::StripTag(ptr);
  if (!partition_alloc::IsManagedByPartitionAlloc(untagged)) {
    return false;
  }
  return partition_alloc::PartitionRoot::GetRootFromAddress(ptr) ==
         allocator_.root();
}

void* GuardedPageAllocator::PartitionOverflowPool::Alloc(size_t size,
                                                         size_t alignment,
                                                         bool crash_on_oom) {
  if (size > kMaxSingleAllocationBytes) {
    if (crash_on_oom) {
      base::TerminateBecauseOutOfMemory(size);
    }
    return nullptr;
  }
  if (alignment > 0u &&
      (!std::has_single_bit(alignment) || alignment > kMaxHardenedAlignment)) {
    return nullptr;
  }

  using partition_alloc::AllocFlags;
  constexpr AllocFlags kOverflowAllocFlags =
      AllocFlags::kReturnNull | AllocFlags::kZeroFill | AllocFlags::kNoHooks;
  void* ptr = nullptr;
  if (alignment > 0u) {
    const size_t aligned = std::max(alignment, sizeof(void*));
    ptr = allocator_.root()->AlignedAlloc<kOverflowAllocFlags>(aligned, size);
  } else {
    ptr = allocator_.root()->Alloc<kOverflowAllocFlags>(
        size, "linux_shader_overflow");
  }
  if (!ptr) {
    if (crash_on_oom) {
      base::TerminateBecauseOutOfMemory(size);
    }
    return nullptr;
  }
  if (!ever_used_.load(std::memory_order_relaxed)) {
    ever_used_.store(true, std::memory_order_release);
  }
  live_allocs_.fetch_add(1u, std::memory_order_release);
  total_allocs_.fetch_add(1u, std::memory_order_relaxed);
  return ptr;
}

void* GuardedPageAllocator::PartitionOverflowPool::Realloc(void* ptr,
                                                           size_t new_size,
                                                           size_t alignment,
                                                           bool crash_on_oom) {
  if (!ptr) {
    return Alloc(new_size, alignment, crash_on_oom);
  }
  if (new_size == 0u) {
    Free(ptr);
    return nullptr;
  }
  void* fresh = Alloc(new_size, alignment, crash_on_oom);
  if (!fresh) {
    return nullptr;
  }
  const size_t copy_bytes = std::min(GetSizeEstimate(ptr), new_size);
  if (copy_bytes > 0u) {
    UNSAFE_BUFFERS(memcpy(fresh, ptr, copy_bytes));
  }
  Free(ptr);
  return fresh;
}

void GuardedPageAllocator::PartitionOverflowPool::Free(void* ptr) {
  if (!ptr) {
    return;
  }
  using partition_alloc::FreeFlags;
  partition_alloc::PartitionRoot::FreeInUnknownRoot<
      FreeFlags::kNoHooks | FreeFlags::kSchedulerLoopQuarantine>(ptr);
  total_frees_.fetch_add(1u, std::memory_order_relaxed);
  // Saturating CAS decrement prevents unsigned underflow if a driver triggers
  // a double-free while another overflow allocation is still live. Release on
  // success pairs with the acquire load in `PointerIsMine()`; relaxed on
  // failure suffices because the loop immediately retries with the loaded
  // value.
  uint64_t live = live_allocs_.load(std::memory_order_relaxed);
  while (live > 0u && !live_allocs_.compare_exchange_weak(
                          live, live - 1u, std::memory_order_release,
                          std::memory_order_relaxed)) {
  }
}

size_t GuardedPageAllocator::PartitionOverflowPool::GetSizeEstimate(
    void* ptr) const {
  return ptr ? partition_alloc::PartitionRoot::GetExternalUsableSize(ptr) : 0u;
}

GuardedPageAllocator::Tier::Tier() = default;

GuardedPageAllocator::Tier::~Tier() {
  if (arena_base != 0u) {
    munmap(reinterpret_cast<void*>(arena_base), arena_len);
    arena_base = 0u;
    arena_len = 0u;
  }
}

bool GuardedPageAllocator::Tier::Init(size_t count,
                                      size_t max_pages,
                                      size_t tier_page_size,
                                      const char* vma_name) {
  static constexpr size_t kMaxTierSlots = 0x00FFFFFFu;
  if (count == 0u || count > kMaxTierSlots || max_pages == 0u) {
    return false;
  }
  page_size = tier_page_size;
  max_data_pages = max_pages;

  base::CheckedNumeric<size_t> stride_checked = max_data_pages;
  stride_checked += 1u;
  stride_checked *= page_size;
  if (!stride_checked.AssignIfValid(&stride_bytes)) {
    return false;
  }
  num_slots = count;

  base::CheckedNumeric<size_t> arena_checked = stride_bytes;
  arena_checked *= num_slots;
  arena_checked += page_size;  // Leading guard page before slot 0.
  if (!arena_checked.AssignIfValid(&arena_len)) {
    return false;
  }

  void* mem =
      mmap(nullptr, arena_len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mem == MAP_FAILED) {
    arena_len = 0u;
    num_slots = 0u;
    return false;
  }
  if (vma_name) {
    prctl(kPrSetVma, kPrSetVmaAnonName, mem, arena_len, vma_name);
  }
  arena_base = reinterpret_cast<uintptr_t>(mem);

  if (!slots.Init(num_slots, page_size, "linux_shader_tier_slots") ||
      !fifo.Init(num_slots, page_size, "linux_shader_tier_fifo")) {
    munmap(mem, arena_len);
    arena_base = 0u;
    arena_len = 0u;
    num_slots = 0u;
    return false;
  }
  const uint32_t slot_count_u32 = base::checked_cast<uint32_t>(num_slots);
  for (uint32_t i = 0u; i < slot_count_u32; ++i) {
    slots[i] = SlotMeta{};
    fifo[i] = i;
  }
  fifo_head = 0u;
  fifo_count = num_slots;
  live_count = 0u;
  const uint64_t seed = base::RandUint64();
  sample_prng_state = (seed != 0u) ? seed : 0x9e3779b97f4a7c15ULL;
  sample_countdown = 0u;
  return true;
}

bool GuardedPageAllocator::Tier::ShouldSampleAllocation() {
  if (fifo_count == 0u) {
    return false;
  }
  // Give 100% guard-page coverage while at least half the tier is free.
  if (fifo_count * 2u > num_slots) {
    sample_countdown = 0u;
    return true;
  }
  // Under pinning pressure (>50% live), adaptively sample like GWP-ASan so
  // later shader compiles still receive guard pages instead of dropping to 0%.
  uint32_t rate = 1024u;
  if (fifo_count * 4u > num_slots) {
    rate = 4u;
  } else if (fifo_count * 8u > num_slots) {
    rate = 16u;
  } else if (fifo_count * 16u > num_slots) {
    rate = 64u;
  } else if (fifo_count * 32u > num_slots) {
    rate = 256u;
  }
  const uint32_t max_interval = 2u * rate - 1u;
  if (sample_countdown > max_interval) {
    sample_countdown = max_interval;
  }
  if (sample_countdown > 0u) {
    --sample_countdown;
    if (sample_countdown > 0u) {
      return false;
    }
  }
  // xorshift64* PRNG producing a randomized interval in [1, 2*rate - 1]
  // (mean = `rate`) so allocation sequences cannot align with fixed strides.
  uint64_t x = sample_prng_state;
  x ^= x >> 12;
  x ^= x << 25;
  x ^= x >> 27;
  sample_prng_state = x;
  const uint64_t rnd = x * 0x2545F4914F6CDD1DULL;
  sample_countdown = static_cast<uint32_t>((rnd % max_interval) + 1u);
  return true;
}

size_t GuardedPageAllocator::Tier::SlotIndexForAddr(uintptr_t addr) const {
  if (!Contains(addr)) {
    return num_slots;
  }
  const size_t offset = addr - arena_base;
  if (offset < page_size) {
    return num_slots;
  }
  const size_t idx = (offset - page_size) / stride_bytes;
  return (idx < num_slots) ? idx : num_slots;
}

uintptr_t GuardedPageAllocator::Tier::SlotDataStart(size_t idx) const {
  return arena_base + page_size + idx * stride_bytes;
}

uintptr_t GuardedPageAllocator::Tier::TrailingGuardAddr(size_t idx) const {
  return SlotDataStart(idx) + max_data_pages * page_size;
}

// static
GuardedPageAllocator::Config GuardedPageAllocator::ConfigForMaxMapCount(
    size_t max_map_count) {
  static constexpr size_t kHighVmaMapCountThreshold = 256000u;
  Config cfg;
  if (max_map_count >= kHighVmaMapCountThreshold) {
    cfg.small_slots = 8192u;
    cfg.medium_slots = 1024u;
    cfg.large_slots = 64u;
  } else if (max_map_count >= 128000u) {
    cfg.small_slots = 6144u;
    cfg.medium_slots = 768u;
    cfg.large_slots = 64u;
  } else if (max_map_count < 32768u) {
    cfg.small_slots = 1024u;
    cfg.medium_slots = 128u;
    cfg.large_slots = 16u;
  }
  return cfg;
}

// static
GuardedPageAllocator::ScopedPtr GuardedPageAllocator::Create(
    const Config& config) {
  void* mem = MmapAllocRaw(sizeof(GuardedPageAllocator));
  if (!mem) {
    return nullptr;
  }
  ScopedPtr alloc(new (mem) GuardedPageAllocator());
  if (!alloc->Init(config)) {
    return nullptr;
  }
  return alloc;
}

// static
void GuardedPageAllocator::Destroy(GuardedPageAllocator* alloc) {
  MmapDelete(alloc);
}

GuardedPageAllocator::GuardedPageAllocator()
    : page_size_(base::GetPageSize()) {}

GuardedPageAllocator::~GuardedPageAllocator() = default;

bool GuardedPageAllocator::Init(const Config& config) {
  static constexpr size_t kMaxRecentGuardedSlots = 4096u;
  if (!small_tier_.Init(config.small_slots, /*max_pages=*/1u, page_size_,
                        "linux_shader_guard_small") ||
      !medium_tier_.Init(config.medium_slots, /*max_pages=*/16u, page_size_,
                         "linux_shader_guard_medium") ||
      !large_tier_.Init(config.large_slots, /*max_pages=*/1024u, page_size_,
                        "linux_shader_guard_large") ||
      !recent_slots_.Init(kMaxRecentGuardedSlots, page_size_,
                          "linux_shader_guard_recent") ||
      !recent_freed_slots_.Init(kMaxRecentGuardedSlots, page_size_,
                                "linux_shader_guard_recent_freed")) {
    return false;
  }
  overflow_pool_.Init();
  return true;
}

bool GuardedPageAllocator::PointerIsMine(void* ptr) const {
  if (!ptr) {
    return false;
  }
  const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
  if (small_tier_.Contains(addr) || medium_tier_.Contains(addr) ||
      large_tier_.Contains(addr)) {
    return true;
  }
  return overflow_pool_.PointerIsMine(ptr);
}

void* GuardedPageAllocator::Alloc(size_t size,
                                  size_t alignment,
                                  bool crash_on_oom) {
  if (size > kMaxSingleAllocationBytes) {
    if (crash_on_oom) {
      base::TerminateBecauseOutOfMemory(size);
    }
    return nullptr;
  }

  const size_t alloc_size = (size == 0u) ? 1u : size;
  const size_t effective_alignment =
      ComputeEffectiveAlignment(alloc_size, alignment);

  if (effective_alignment <= page_size_) {
    Tier* tier = nullptr;
    uint32_t tier_idx = 0u;
    if (alloc_size <= page_size_ && small_tier_.num_slots > 0u) {
      tier = &small_tier_;
      tier_idx = 0u;
    } else if (alloc_size <= 16u * page_size_ && medium_tier_.num_slots > 0u) {
      tier = &medium_tier_;
      tier_idx = 1u;
    } else if (alloc_size <= 1024u * page_size_ && large_tier_.num_slots > 0u) {
      tier = &large_tier_;
      tier_idx = 2u;
    }

    if (tier) {
      ScopedPthreadLock lock(&mutex_);
      if (void* p = AllocFromTierLocked(*tier, tier_idx, size, alloc_size,
                                        effective_alignment)) {
        return p;
      }
    }
  }

  return overflow_pool_.Alloc(size, alignment, crash_on_oom);
}

void* GuardedPageAllocator::Realloc(void* ptr,
                                    size_t new_size,
                                    size_t alignment,
                                    bool crash_on_oom) {
  if (!ptr) {
    return Alloc(new_size, alignment, crash_on_oom);
  }
  if (new_size == 0u) {
    Free(ptr);
    return nullptr;
  }

  const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
  if (const Tier* tier = FindTierForAddr(addr)) {
    size_t old_size = 0u;
    {
      ScopedPthreadLock lock(&mutex_);
      const size_t idx = tier->SlotIndexForAddr(addr);
      if (idx >= tier->num_slots) {
        ShaderCompilerHardenerInvalidFreeTrap();
      }
      const SlotMeta& meta = tier->slots[idx];
      if (meta.state == SlotState::kQuarantined) {
        ShaderCompilerHardenerDoubleFreeTrap();
      }
      if (meta.state != SlotState::kAllocated || meta.user_addr != addr) {
        ShaderCompilerHardenerInvalidFreeTrap();
      }
      VerifySlotCanaries(meta, tier->TrailingGuardAddr(idx));
      old_size = meta.requested_size;
    }
    void* fresh = Alloc(new_size, alignment, crash_on_oom);
    if (!fresh) {
      return nullptr;
    }
    const size_t copy_bytes = std::min(old_size, new_size);
    if (copy_bytes > 0u) {
      UNSAFE_BUFFERS(memcpy(fresh, ptr, copy_bytes));
    }
    Free(ptr);
    return fresh;
  }

  if (overflow_pool_.PointerIsMine(ptr)) {
    return overflow_pool_.Realloc(ptr, new_size, alignment, crash_on_oom);
  }
  ShaderCompilerHardenerInvalidFreeTrap();
}

void GuardedPageAllocator::Free(void* ptr) {
  if (!ptr) {
    return;
  }
  const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
  if (Tier* tier = FindTierForAddr(addr)) {
    ScopedPthreadLock lock(&mutex_);
    FreeInTierLocked(*tier, addr);
    return;
  }
  if (overflow_pool_.PointerIsMine(ptr)) {
    overflow_pool_.Free(ptr);
    return;
  }
  ShaderCompilerHardenerInvalidFreeTrap();
}

size_t GuardedPageAllocator::GetSizeEstimate(void* ptr) const {
  if (!ptr) {
    return 0u;
  }
  const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
  if (const Tier* tier = FindTierForAddr(addr)) {
    ScopedPthreadLock lock(&mutex_);
    const size_t idx = tier->SlotIndexForAddr(addr);
    if (idx >= tier->num_slots) {
      ShaderCompilerHardenerInvalidFreeTrap();
    }
    const SlotMeta& meta = tier->slots[idx];
    if (meta.state != SlotState::kAllocated || meta.user_addr != addr) {
      ShaderCompilerHardenerInvalidFreeTrap();
    }
    return meta.requested_size;
  }
  if (overflow_pool_.PointerIsMine(ptr)) {
    return overflow_pool_.GetSizeEstimate(ptr);
  }
  return 0u;
}

void GuardedPageAllocator::OnCompileScopeExit() {
  ScopedPthreadLock lock(&mutex_);
  stats_.canary_sweeps++;
  Tier* const tiers[3] = {&small_tier_, &medium_tier_, &large_tier_};
  for (size_t i = 0u; i < recent_slots_count_; ++i) {
    const uint32_t packed = recent_slots_[i];
    const uint32_t tier_idx = packed >> 24u;
    const size_t slot_idx = static_cast<size_t>(packed & 0x00FFFFFFu);
    if (tier_idx >= 3u) {
      continue;
    }
    Tier& tier = *UNSAFE_BUFFERS(tiers[tier_idx]);
    if (slot_idx >= tier.num_slots) {
      continue;
    }
    const SlotMeta& meta = tier.slots[slot_idx];
    if (meta.state == SlotState::kAllocated) {
      VerifySlotCanaries(meta, tier.TrailingGuardAddr(slot_idx));
    }
  }
  recent_slots_count_ = 0u;

  // Verify 0xFE poison on recently freed small/medium slots so intra-compile
  // UAF writes trap on scope exit without waiting for FIFO reclaim.
  static constexpr size_t kMaxReclaimPoisonVerifyBytes = 256u * 1024u;
  size_t verified_bytes = 0u;
  for (size_t i = 0u;
       i < recent_freed_count_ && verified_bytes < kMaxReclaimPoisonVerifyBytes;
       ++i) {
    const uint32_t packed = recent_freed_slots_[i];
    const uint32_t tier_idx = packed >> 24u;
    const size_t slot_idx = static_cast<size_t>(packed & 0x00FFFFFFu);
    if (tier_idx >= 2u) {
      continue;
    }
    Tier& tier = *UNSAFE_BUFFERS(tiers[tier_idx]);
    if (slot_idx >= tier.num_slots) {
      continue;
    }
    const SlotMeta& meta = tier.slots[slot_idx];
    if (meta.state == SlotState::kQuarantined && meta.mapped_rw &&
        meta.requested_size > 0u) {
      VerifyAllBytesEqual(UNSAFE_BUFFERS(base::span<const uint8_t>(
                              reinterpret_cast<const uint8_t*>(meta.user_addr),
                              meta.requested_size)),
                          kQuarantinePoisonByte,
                          ByteCheckViolation::kQuarantineUafWrite);
      verified_bytes += meta.requested_size;
    }
  }
  recent_freed_count_ = 0u;
}

LinuxShaderCompilerHardenerStats GuardedPageAllocator::GetStats() const {
  LinuxShaderCompilerHardenerStats out;
  {
    ScopedPthreadLock lock(&mutex_);
    out = stats_;
  }
  if (overflow_pool_.EverUsed()) {
    const uint64_t overflow_allocs = overflow_pool_.total_allocs();
    const uint64_t overflow_frees = overflow_pool_.total_frees();
    out.total_allocs += overflow_allocs;
    out.total_frees += overflow_frees;
    out.live_allocs += (overflow_allocs >= overflow_frees)
                           ? (overflow_allocs - overflow_frees)
                           : 0u;
    out.overflow_allocs += overflow_allocs;
  }
  return out;
}

std::string GuardedPageAllocator::FormatPoolBounds() const {
  return base::StringPrintf(
      "S:0x%zx-0x%zx M:0x%zx-0x%zx L:0x%zx-0x%zx", small_tier_.arena_base,
      small_tier_.arena_base + small_tier_.arena_len, medium_tier_.arena_base,
      medium_tier_.arena_base + medium_tier_.arena_len, large_tier_.arena_base,
      large_tier_.arena_base + large_tier_.arena_len);
}

// static
size_t GuardedPageAllocator::ComputeEffectiveAlignment(
    size_t size,
    size_t requested_alignment) {
  if (requested_alignment > 0u && std::has_single_bit(requested_alignment)) {
    return requested_alignment;
  }
  if (size >= 16u) {
    return 16u;
  }
  if (size >= 8u) {
    return 8u;
  }
  if (size >= 4u) {
    return 4u;
  }
  if (size >= 2u) {
    return 2u;
  }
  return 1u;
}

// static
void GuardedPageAllocator::WriteSlotCanaries(const SlotMeta& meta,
                                             uintptr_t trailing_guard) {
  const size_t leading_len =
      std::min(meta.user_addr - meta.rw_start, kLeadingGuardedCanaryBytes);
  if (leading_len > 0u) {
    UNSAFE_BUFFERS(memset(reinterpret_cast<void*>(meta.user_addr - leading_len),
                          kGuardedCanaryByte, leading_len));
  }
  const uintptr_t payload_end = meta.user_addr + meta.requested_size;
  if (trailing_guard > payload_end) {
    UNSAFE_BUFFERS(memset(reinterpret_cast<void*>(payload_end),
                          kGuardedCanaryByte, trailing_guard - payload_end));
  }
}

// static
void GuardedPageAllocator::VerifySlotCanaries(const SlotMeta& meta,
                                              uintptr_t trailing_guard) {
  const size_t leading_len =
      std::min(meta.user_addr - meta.rw_start, kLeadingGuardedCanaryBytes);
  if (leading_len > 0u) {
    VerifyAllBytesEqual(
        UNSAFE_BUFFERS(base::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(meta.user_addr - leading_len),
            leading_len)),
        kGuardedCanaryByte, ByteCheckViolation::kUnderflowCanary);
  }
  const uintptr_t payload_end = meta.user_addr + meta.requested_size;
  if (trailing_guard > payload_end) {
    VerifyAllBytesEqual(UNSAFE_BUFFERS(base::span<const uint8_t>(
                            reinterpret_cast<const uint8_t*>(payload_end),
                            trailing_guard - payload_end)),
                        kGuardedCanaryByte,
                        ByteCheckViolation::kTrailingCanary);
  }
}

std::optional<GuardedPageAllocator::SlotMappingLayout>
GuardedPageAllocator::PrepareDynamicTierSlotLocked(uintptr_t trailing_guard,
                                                   size_t alloc_size,
                                                   size_t effective_alignment) {
  const size_t pages_needed =
      base::bits::AlignUp<size_t>(alloc_size, page_size_) / page_size_;
  SlotMappingLayout layout;
  layout.rw_len = pages_needed * page_size_;
  layout.rw_start = trailing_guard - layout.rw_len;
  layout.user_addr = base::bits::AlignDown<size_t>(trailing_guard - alloc_size,
                                                   effective_alignment);
  if (mprotect(reinterpret_cast<void*>(layout.rw_start), layout.rw_len,
               PROT_READ | PROT_WRITE) != 0) {
    return std::nullopt;
  }
  return layout;
}

std::optional<GuardedPageAllocator::SlotMappingLayout>
GuardedPageAllocator::PrepareStaticTierSlotLocked(const Tier& tier,
                                                  SlotMeta& meta,
                                                  uintptr_t data_start,
                                                  uintptr_t trailing_guard,
                                                  size_t alloc_size,
                                                  size_t effective_alignment) {
  SlotMappingLayout layout;
  layout.rw_start = data_start;
  layout.rw_len = tier.max_data_pages * page_size_;
  layout.user_addr = base::bits::AlignDown<size_t>(trailing_guard - alloc_size,
                                                   effective_alignment);
  if (!meta.mapped_rw) {
    if (mprotect(reinterpret_cast<void*>(layout.rw_start), layout.rw_len,
                 PROT_READ | PROT_WRITE) != 0) {
      return std::nullopt;
    }
    meta.mapped_rw = true;
  } else if (meta.state == SlotState::kQuarantined &&
             meta.requested_size > 0u) {
    VerifyAllBytesEqual(UNSAFE_BUFFERS(base::span<const uint8_t>(
                            reinterpret_cast<const uint8_t*>(meta.user_addr),
                            meta.requested_size)),
                        kQuarantinePoisonByte,
                        ByteCheckViolation::kQuarantineUafWrite);
  }
  return layout;
}

void* GuardedPageAllocator::AllocFromTierLocked(Tier& tier,
                                                uint32_t tier_idx,
                                                size_t requested_size,
                                                size_t alloc_size,
                                                size_t effective_alignment) {
  if (!tier.ShouldSampleAllocation()) {
    return nullptr;
  }

  const uint32_t slot_idx = tier.fifo[tier.fifo_head];
  SlotMeta& meta = tier.slots[slot_idx];
  const uintptr_t data_start = tier.SlotDataStart(slot_idx);
  const uintptr_t trailing_guard = tier.TrailingGuardAddr(slot_idx);
  const bool is_dynamic_tier = (&tier == &large_tier_);

  std::optional<SlotMappingLayout> layout =
      is_dynamic_tier
          ? PrepareDynamicTierSlotLocked(trailing_guard, alloc_size,
                                         effective_alignment)
          : PrepareStaticTierSlotLocked(tier, meta, data_start, trailing_guard,
                                        alloc_size, effective_alignment);
  if (!layout) {
    return nullptr;
  }

  tier.fifo_head = (tier.fifo_head + 1u) % tier.num_slots;
  tier.fifo_count--;
  tier.live_count++;

  const bool needs_zero_fill =
      meta.needs_zero ||
      (!is_dynamic_tier && meta.state == SlotState::kQuarantined);
  meta.user_addr = layout->user_addr;
  meta.rw_start = layout->rw_start;
  meta.rw_len = layout->rw_len;
  meta.requested_size = requested_size;
  meta.state = SlotState::kAllocated;

  if (needs_zero_fill && requested_size > 0u) {
    UNSAFE_BUFFERS(
        memset(reinterpret_cast<void*>(layout->user_addr), 0, requested_size));
  }
  WriteSlotCanaries(meta, trailing_guard);

  if (recent_slots_count_ < recent_slots_.size()) {
    recent_slots_[recent_slots_count_++] =
        (tier_idx << 24u) | (slot_idx & 0x00FFFFFFu);
  }

  stats_.total_allocs++;
  stats_.live_allocs++;
  stats_.peak_live_allocs =
      std::max(stats_.peak_live_allocs, stats_.live_allocs);
  return reinterpret_cast<void*>(layout->user_addr);
}

GuardedPageAllocator::Tier* GuardedPageAllocator::FindTierForAddr(
    uintptr_t addr) {
  if (small_tier_.Contains(addr)) {
    return &small_tier_;
  }
  if (medium_tier_.Contains(addr)) {
    return &medium_tier_;
  }
  if (large_tier_.Contains(addr)) {
    return &large_tier_;
  }
  return nullptr;
}

const GuardedPageAllocator::Tier* GuardedPageAllocator::FindTierForAddr(
    uintptr_t addr) const {
  if (small_tier_.Contains(addr)) {
    return &small_tier_;
  }
  if (medium_tier_.Contains(addr)) {
    return &medium_tier_;
  }
  if (large_tier_.Contains(addr)) {
    return &large_tier_;
  }
  return nullptr;
}

void GuardedPageAllocator::FreeLargeTierSlotLocked(Tier& tier,
                                                   size_t idx,
                                                   SlotMeta& meta) {
  const uintptr_t replace_start =
      meta.needs_zero ? tier.SlotDataStart(idx) : meta.rw_start;
  const size_t replace_len =
      meta.needs_zero ? (tier.max_data_pages * page_size_) : meta.rw_len;
  void* replaced =
      mmap(reinterpret_cast<void*>(replace_start), replace_len, PROT_NONE,
           MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (replaced != MAP_FAILED) {
    meta.needs_zero = false;
  } else {
    meta.needs_zero = (madvise(reinterpret_cast<void*>(replace_start),
                               replace_len, MADV_DONTNEED) != 0);
    if (mprotect(reinterpret_cast<void*>(meta.rw_start), meta.rw_len,
                 PROT_NONE) != 0) {
      base::ImmediateCrash();
    }
  }

  meta.user_addr = 0u;
  meta.rw_start = 0u;
  meta.rw_len = 0u;
  meta.requested_size = 0u;
  meta.state = SlotState::kQuarantined;
  meta.mapped_rw = false;

  const size_t tail = (tier.fifo_head + tier.fifo_count) % tier.num_slots;
  tier.fifo[tail] = base::checked_cast<uint32_t>(idx);
  tier.fifo_count++;
}

void GuardedPageAllocator::FreeInTierLocked(Tier& tier, uintptr_t addr) {
  const size_t idx = tier.SlotIndexForAddr(addr);
  if (idx >= tier.num_slots) {
    ShaderCompilerHardenerInvalidFreeTrap();
  }
  SlotMeta& meta = tier.slots[idx];
  if (meta.state == SlotState::kQuarantined) {
    ShaderCompilerHardenerDoubleFreeTrap();
  }
  if (meta.state != SlotState::kAllocated || meta.user_addr != addr) {
    ShaderCompilerHardenerInvalidFreeTrap();
  }

  VerifySlotCanaries(meta, tier.TrailingGuardAddr(idx));

  stats_.total_frees++;
  if (stats_.live_allocs > 0u) {
    stats_.live_allocs--;
  }
  if (tier.live_count > 0u) {
    tier.live_count--;
  }

  if (&tier == &large_tier_) {
    FreeLargeTierSlotLocked(tier, idx, meta);
    return;
  }

  if (meta.requested_size > 0u) {
    UNSAFE_BUFFERS(memset(reinterpret_cast<void*>(meta.user_addr),
                          kQuarantinePoisonByte, meta.requested_size));
  }
  meta.state = SlotState::kQuarantined;

  const size_t tail = (tier.fifo_head + tier.fifo_count) % tier.num_slots;
  tier.fifo[tail] = base::checked_cast<uint32_t>(idx);
  tier.fifo_count++;

  if (recent_freed_count_ < recent_freed_slots_.size()) {
    const uint32_t tier_idx = (&tier == &small_tier_) ? 0u : 1u;
    recent_freed_slots_[recent_freed_count_++] =
        (tier_idx << 24u) | (base::checked_cast<uint32_t>(idx) & 0x00FFFFFFu);
  }
}

#endif  // LINUX_SHADER_HARDENER_SUPPORTED

namespace {

#if LINUX_SHADER_HARDENER_SUPPORTED

// Process-wide singleton state for the allocator_shim hardener.
//
// Thread-safety: `allocator` is written once in `InstallHardener()` before
// `active.store(true, release)` and read only after `active.load(acquire)`.
// `thread_cleanup_key` is likewise published via `thread_cleanup_key_valid`
// release/acquire synchronization. All other fields are atomic.
struct GlobalHardenerState {
  std::atomic<bool> initialized = false;
  std::atomic<bool> active = false;
  std::atomic<bool> has_ever_allocated = false;
  std::atomic<int32_t> active_shader_compiles = 0;
  std::atomic<size_t> cached_max_map_count = kDefaultMaxMapCount;
  std::atomic<bool> max_map_count_read = false;
  std::atomic<pid_t> gpu_main_tid = 0;
  std::atomic<uint64_t> last_overflow_count = 0u;
  // Owned via mmap; lives until process exit or test teardown.
  RAW_PTR_EXCLUSION GuardedPageAllocator* allocator = nullptr;
  pthread_key_t thread_cleanup_key = 0;
  std::atomic<bool> thread_cleanup_key_valid = false;
};

constinit GlobalHardenerState g_state;

// Lock-free static .bss per-thread table replacing `thread_local` so
// allocator_shim hooks never invoke dynamic TLS (`__tls_get_addr`).
constexpr size_t kThreadTableSize = 4096u;
static_assert(std::has_single_bit(kThreadTableSize));

constexpr uintptr_t kEmptyThreadKey = 0u;
constexpr uintptr_t kFallbackThreadKey = 1u;
constexpr uintptr_t kTombstoneThreadKey = 2u;

// Per-thread state slot.
//
// Thread-safety: claiming `thread_key` via CAS grants the claiming thread
// exclusive single-thread ownership of all non-atomic fields until
// `OnThreadExit()` resets them and releases `thread_key` to
// `kTombstoneThreadKey`.
struct ThreadSlot {
  std::atomic<uintptr_t> thread_key = kEmptyThreadKey;
  int32_t compile_depth = 0;
  bool in_hardener = false;
  int8_t thread_class = kThreadUnknown;
  uint8_t recheck_count = 0u;
};

constinit std::array<ThreadSlot, kThreadTableSize> g_thread_slots = {};

class ScopedReentrancyGuard {
  STACK_ALLOCATED();

 public:
  explicit ScopedReentrancyGuard(ThreadSlot* slot)
      : slot_(slot), prev_(slot ? slot->in_hardener : false) {
    if (slot_) {
      slot_->in_hardener = true;
    }
  }
  ScopedReentrancyGuard(const ScopedReentrancyGuard&) = delete;
  ScopedReentrancyGuard& operator=(const ScopedReentrancyGuard&) = delete;
  ~ScopedReentrancyGuard() {
    if (slot_) {
      slot_->in_hardener = prev_;
    }
  }

 private:
  RAW_PTR_EXCLUSION ThreadSlot* const slot_;
  const bool prev_;
};

void OnThreadExit(void* arg) {
  auto* slot = static_cast<ThreadSlot*>(arg);
  if (!slot) {
    return;
  }
  slot->compile_depth = 0;
  slot->in_hardener = false;
  slot->thread_class = kThreadUnknown;
  slot->recheck_count = 0u;
  slot->thread_key.store(kTombstoneThreadKey, std::memory_order_release);
}

ALWAYS_INLINE uintptr_t CurrentThreadKey() {
  static_assert(sizeof(pthread_t) == sizeof(uintptr_t));
  const uintptr_t key = base::bit_cast<uintptr_t>(pthread_self());
  return (key > kTombstoneThreadKey) ? key : kFallbackThreadKey;
}

ALWAYS_INLINE size_t ThreadSlotIndex(uintptr_t key) {
  // MurmurHash3 64-bit finalizer (fmix64) to spread page-/cache-line-aligned
  // `pthread_t` addresses evenly across `g_thread_slots`.
  uint64_t h = static_cast<uint64_t>(key);
  h ^= h >> 33u;
  h *= 0xff51afd7ed558ccdULL;
  h ^= h >> 33u;
  return static_cast<size_t>(h) & (kThreadTableSize - 1u);
}

ALWAYS_INLINE ThreadSlot* FindThreadSlotReadOnly(uintptr_t key) {
  const size_t start = ThreadSlotIndex(key);
  for (size_t probe = 0u; probe < kThreadTableSize; ++probe) {
    ThreadSlot& slot =
        g_thread_slots[(start + probe) & (kThreadTableSize - 1u)];
    const uintptr_t existing = slot.thread_key.load(std::memory_order_acquire);
    if (existing == key) {
      return &slot;
    }
    if (existing == kEmptyThreadKey) {
      return nullptr;
    }
  }
  return nullptr;
}

NOINLINE ThreadSlot* ClaimThreadSlotSlowPath(uintptr_t key, size_t start) {
  for (int attempt = 0; attempt < 4; ++attempt) {
    size_t first_tombstone = kThreadTableSize;
    size_t empty_idx = kThreadTableSize;
    for (size_t probe = 0u; probe < kThreadTableSize; ++probe) {
      const size_t idx = (start + probe) & (kThreadTableSize - 1u);
      ThreadSlot& slot = g_thread_slots[idx];
      const uintptr_t existing =
          slot.thread_key.load(std::memory_order_acquire);
      if (existing == key) {
        return &slot;
      }
      if (existing == kTombstoneThreadKey &&
          first_tombstone == kThreadTableSize) {
        first_tombstone = idx;
      } else if (existing == kEmptyThreadKey) {
        empty_idx = idx;
        break;
      }
    }
    const size_t claim_idx =
        (first_tombstone < kThreadTableSize) ? first_tombstone : empty_idx;
    if (claim_idx >= kThreadTableSize) {
      return nullptr;
    }
    ThreadSlot& slot = g_thread_slots[claim_idx];
    uintptr_t expected = (first_tombstone < kThreadTableSize)
                             ? kTombstoneThreadKey
                             : kEmptyThreadKey;
    if (slot.thread_key.compare_exchange_strong(expected, key,
                                                std::memory_order_acq_rel,
                                                std::memory_order_acquire)) {
      slot.compile_depth = 0;
      slot.in_hardener = false;
      slot.thread_class = kThreadUnknown;
      slot.recheck_count = 0u;
      if (g_state.thread_cleanup_key_valid.load(std::memory_order_acquire)) {
        // Guard against glibc allocating a 2nd-level TLS block via calloc()
        // when `thread_cleanup_key` >= PTHREAD_KEY_2NDLEVEL_SIZE (32).
        ScopedReentrancyGuard guard(&slot);
        pthread_setspecific(g_state.thread_cleanup_key, &slot);
      }
      return &slot;
    }
  }
  return nullptr;
}

ALWAYS_INLINE ThreadSlot* GetOrCreateThreadSlot(uintptr_t key) {
  const size_t start = ThreadSlotIndex(key);
  ThreadSlot& first = g_thread_slots[start];
  if (first.thread_key.load(std::memory_order_acquire) == key) {
    return &first;
  }
  return ClaimThreadSlotSlowPath(key, start);
}

NOINLINE bool ClassifyCurrentThreadAndCheck(ThreadSlot& slot) {
  static constexpr uint8_t kThreadNameRecheckLimit = 16u;
  char name[16] = {};
  prctl(PR_GET_NAME, name, 0, 0, 0);
  const pid_t tid = static_cast<pid_t>(syscall(SYS_gettid));
  const pid_t main_tid = g_state.gpu_main_tid.load(std::memory_order_relaxed);
  const bool is_main = (main_tid != 0 && tid == main_tid);
  const int8_t thread_class =
      ClassifyThreadName(std::string_view(name), is_main);
  if (thread_class != kThreadUnknown) {
    slot.thread_class = thread_class;
  } else if (++slot.recheck_count >= kThreadNameRecheckLimit) {
    slot.thread_class = kThreadDriverWorker;
  }
  if (slot.thread_class == kThreadDedicatedShader) {
    return true;
  }
  if (slot.thread_class == kThreadDriverWorker) {
    return g_state.active_shader_compiles.load(std::memory_order_relaxed) > 0;
  }
  return false;
}

ALWAYS_INLINE bool ShouldHardenThread(ThreadSlot& slot) {
  if (slot.compile_depth > 0) {
    return true;
  }
  const int8_t thread_class = slot.thread_class;
  if (thread_class == kThreadChrome) {
    return false;
  }
  if (thread_class == kThreadDedicatedShader) {
    return true;
  }
  if (thread_class == kThreadDriverWorker) {
    return g_state.active_shader_compiles.load(std::memory_order_relaxed) > 0;
  }
  return ClassifyCurrentThreadAndCheck(slot);
}

ALWAYS_INLINE bool ActiveHardenerOwns(void* ptr) {
  // `has_ever_allocated` is a monotonic false->true fast-path hint skipping
  // arena checks before the first hardened allocation. Relaxed ordering is
  // safe because any thread receiving a hardened pointer to free/realloc must
  // synchronize-with the allocating thread (which stored `true` before
  // returning `ptr`), and `g_state.active` acquire-load orders `allocator`.
  if (!ptr || !g_state.has_ever_allocated.load(std::memory_order_relaxed) ||
      !g_state.active.load(std::memory_order_acquire)) {
    return false;
  }
  return g_state.allocator && g_state.allocator->PointerIsMine(ptr);
}

ALWAYS_INLINE bool SupportsHardenedRequest(size_t size, size_t alignment) {
  return size <= kMaxSingleAllocationBytes &&
         (alignment == 0u || (std::has_single_bit(alignment) &&
                              alignment <= kMaxHardenedAlignment));
}

// Forward declaration for dispatch table self-reference.
extern allocator_shim::AllocatorDispatch g_allocator_dispatch;

ALWAYS_INLINE void* TryAllocHardened(size_t size,
                                     size_t alignment,
                                     bool crash_on_oom) {
  if (!SupportsHardenedRequest(size, alignment) ||
      !g_state.active.load(std::memory_order_acquire)) {
    return nullptr;
  }
  ThreadSlot* slot = GetOrCreateThreadSlot(CurrentThreadKey());
  if (!slot || slot->in_hardener || !ShouldHardenThread(*slot)) {
    return nullptr;
  }
  ScopedReentrancyGuard guard(slot);
  if (!g_state.allocator) {
    return nullptr;
  }
  void* ptr = g_state.allocator->Alloc(size, alignment, crash_on_oom);
  if (ptr && !g_state.has_ever_allocated.load(std::memory_order_relaxed)) {
    // Published before `ptr` is returned to the caller (see comment in
    // `ActiveHardenerOwns()`).
    g_state.has_ever_allocated.store(true, std::memory_order_relaxed);
  }
  return ptr;
}

// Migrates a hardened allocation to `g_allocator_dispatch.next` when `realloc`
// requests a size or alignment outside what the hardener supports.
void* ReallocHardenedToNext(void* address,
                            size_t size,
                            size_t alignment,
                            bool crash_on_oom,
                            allocator_shim::AllocToken alloc_token,
                            void* context) {
  const size_t old_size =
      g_state.allocator ? g_state.allocator->GetSizeEstimate(address) : 0u;
  void* new_ptr = nullptr;
  if (alignment > 0u) {
    if (crash_on_oom) {
      new_ptr = g_allocator_dispatch.next->aligned_malloc_function
                    ? g_allocator_dispatch.next->aligned_malloc_function(
                          size, alignment, alloc_token, context)
                    : g_allocator_dispatch.next->alloc_aligned_function(
                          alignment, size, alloc_token, context);
    } else {
      new_ptr =
          g_allocator_dispatch.next->aligned_malloc_unchecked_function
              ? g_allocator_dispatch.next->aligned_malloc_unchecked_function(
                    size, alignment, alloc_token, context)
              : g_allocator_dispatch.next->alloc_aligned_unchecked_function(
                    alignment, size, alloc_token, context);
    }
  } else if (crash_on_oom) {
    new_ptr =
        g_allocator_dispatch.next->alloc_function(size, alloc_token, context);
  } else {
    new_ptr = g_allocator_dispatch.next->alloc_unchecked_function(
        size, alloc_token, context);
  }
  if (!new_ptr) {
    return nullptr;
  }
  const size_t copy_bytes = std::min(old_size, size);
  if (copy_bytes > 0u) {
    // SAFETY: `address` is a live hardened allocation of `old_size` bytes and
    // `new_ptr` was just allocated with `size >= copy_bytes` bytes.
    UNSAFE_BUFFERS(memcpy(new_ptr, address, copy_bytes));
  }
  if (g_state.allocator) {
    g_state.allocator->Free(address);
  }
  return new_ptr;
}

ALWAYS_INLINE std::optional<void*> TryReallocHardened(
    void* address,
    size_t size,
    size_t alignment,
    bool crash_on_oom,
    allocator_shim::AllocToken alloc_token,
    void* context) {
  if (!address) {
    if (void* p = TryAllocHardened(size, alignment, crash_on_oom)) {
      return p;
    }
    return std::nullopt;
  }
  if (!ActiveHardenerOwns(address)) {
    return std::nullopt;
  }
  const uintptr_t key = CurrentThreadKey();
  ThreadSlot* slot = FindThreadSlotReadOnly(key);
  if (slot && slot->in_hardener) {
    return std::nullopt;
  }
  if (!slot) {
    slot = GetOrCreateThreadSlot(key);
  }
  ScopedReentrancyGuard guard(slot);
  if (size > 0u && !SupportsHardenedRequest(size, alignment)) {
    return ReallocHardenedToNext(address, size, alignment, crash_on_oom,
                                 alloc_token, context);
  }
  return g_state.allocator ? g_state.allocator->Realloc(address, size,
                                                        alignment, crash_on_oom)
                           : nullptr;
}

ALWAYS_INLINE bool TryFreeHardened(void* ptr) {
  if (!ActiveHardenerOwns(ptr)) {
    return false;
  }
  const uintptr_t key = CurrentThreadKey();
  ThreadSlot* slot = FindThreadSlotReadOnly(key);
  if (slot && slot->in_hardener) {
    return false;
  }
  if (!slot) {
    slot = GetOrCreateThreadSlot(key);
  }
  ScopedReentrancyGuard guard(slot);
  if (g_state.allocator) {
    g_state.allocator->Free(ptr);
  }
  return true;
}

void* AllocFn(size_t size,
              allocator_shim::AllocToken alloc_token,
              void* context) {
  if (void* p = TryAllocHardened(size, /*alignment=*/0u,
                                 /*crash_on_oom=*/true)) {
    return p;
  }
  MUSTTAIL return g_allocator_dispatch.next->alloc_function(size, alloc_token,
                                                            context);
}

void* AllocUncheckedFn(size_t size,
                       allocator_shim::AllocToken alloc_token,
                       void* context) {
  if (void* p = TryAllocHardened(size, /*alignment=*/0u,
                                 /*crash_on_oom=*/false)) {
    return p;
  }
  MUSTTAIL return g_allocator_dispatch.next->alloc_unchecked_function(
      size, alloc_token, context);
}

void* AllocZeroInitializedFn(size_t n,
                             size_t size,
                             allocator_shim::AllocToken alloc_token,
                             void* context) {
  size_t total = 0u;
  if ((base::CheckedNumeric<size_t>(n) * size).AssignIfValid(&total)) {
    // Hardened allocations are already zero-initialized.
    if (void* p = TryAllocHardened(total, /*alignment=*/0u,
                                   /*crash_on_oom=*/true)) {
      return p;
    }
  }
  MUSTTAIL return g_allocator_dispatch.next->alloc_zero_initialized_function(
      n, size, alloc_token, context);
}

void* AllocZeroInitializedUncheckedFn(size_t n,
                                      size_t size,
                                      allocator_shim::AllocToken alloc_token,
                                      void* context) {
  size_t total = 0u;
  if ((base::CheckedNumeric<size_t>(n) * size).AssignIfValid(&total)) {
    if (void* p = TryAllocHardened(total, /*alignment=*/0u,
                                   /*crash_on_oom=*/false)) {
      return p;
    }
  }
  MUSTTAIL return g_allocator_dispatch.next
      ->alloc_zero_initialized_unchecked_function(n, size, alloc_token,
                                                  context);
}

void* AllocAlignedFn(size_t alignment,
                     size_t size,
                     allocator_shim::AllocToken alloc_token,
                     void* context) {
  if (void* p = TryAllocHardened(size, alignment, /*crash_on_oom=*/true)) {
    return p;
  }
  MUSTTAIL return g_allocator_dispatch.next->alloc_aligned_function(
      alignment, size, alloc_token, context);
}

void* AllocAlignedUncheckedFn(size_t alignment,
                              size_t size,
                              allocator_shim::AllocToken alloc_token,
                              void* context) {
  if (void* p = TryAllocHardened(size, alignment, /*crash_on_oom=*/false)) {
    return p;
  }
  MUSTTAIL return g_allocator_dispatch.next->alloc_aligned_unchecked_function(
      alignment, size, alloc_token, context);
}

void* ReallocFn(void* address,
                size_t size,
                allocator_shim::AllocToken alloc_token,
                void* context) {
  if (std::optional<void*> result =
          TryReallocHardened(address, size, /*alignment=*/0u,
                             /*crash_on_oom=*/true, alloc_token, context)) {
    return *result;
  }
  MUSTTAIL return g_allocator_dispatch.next->realloc_function(
      address, size, alloc_token, context);
}

void* ReallocUncheckedFn(void* address,
                         size_t size,
                         allocator_shim::AllocToken alloc_token,
                         void* context) {
  if (std::optional<void*> result =
          TryReallocHardened(address, size, /*alignment=*/0u,
                             /*crash_on_oom=*/false, alloc_token, context)) {
    return *result;
  }
  MUSTTAIL return g_allocator_dispatch.next->realloc_unchecked_function(
      address, size, alloc_token, context);
}

void FreeFn(void* address, void* context) {
  if (TryFreeHardened(address)) {
    return;
  }
  MUSTTAIL return g_allocator_dispatch.next->free_function(address, context);
}

void FreeWithSizeFn(void* ptr, size_t size, void* context) {
  if (TryFreeHardened(ptr)) {
    return;
  }
  MUSTTAIL return g_allocator_dispatch.next->free_with_size_function(ptr, size,
                                                                     context);
}

void FreeWithAlignmentFn(void* ptr, size_t alignment, void* context) {
  if (TryFreeHardened(ptr)) {
    return;
  }
  MUSTTAIL return g_allocator_dispatch.next->free_with_alignment_function(
      ptr, alignment, context);
}

void FreeWithSizeAndAlignmentFn(void* ptr,
                                size_t size,
                                size_t alignment,
                                void* context) {
  if (TryFreeHardened(ptr)) {
    return;
  }
  MUSTTAIL return g_allocator_dispatch.next
      ->free_with_size_and_alignment_function(ptr, size, alignment, context);
}

size_t GetSizeEstimateFn(void* address, void* context) {
  if (ActiveHardenerOwns(address)) {
    const uintptr_t key = CurrentThreadKey();
    ThreadSlot* slot = FindThreadSlotReadOnly(key);
    if (!slot || !slot->in_hardener) {
      if (!slot) {
        slot = GetOrCreateThreadSlot(key);
      }
      ScopedReentrancyGuard guard(slot);
      return g_state.allocator ? g_state.allocator->GetSizeEstimate(address)
                               : 0u;
    }
  }
  MUSTTAIL return g_allocator_dispatch.next->get_size_estimate_function(
      address, context);
}

bool ClaimedAddressFn(void* address, void* context) {
  if (ActiveHardenerOwns(address)) {
    const ThreadSlot* slot = FindThreadSlotReadOnly(CurrentThreadKey());
    if (!slot || !slot->in_hardener) {
      return true;
    }
  }
  MUSTTAIL return g_allocator_dispatch.next->claimed_address_function(address,
                                                                      context);
}

void BatchFreeFn(void** to_be_freed, unsigned num_to_be_freed, void* context) {
  if (g_state.has_ever_allocated.load(std::memory_order_relaxed) &&
      g_state.active.load(std::memory_order_acquire)) {
    bool any_mine = false;
    for (unsigned i = 0u; i < num_to_be_freed; ++i) {
      if (ActiveHardenerOwns(UNSAFE_BUFFERS(to_be_freed[i]))) {
        any_mine = true;
        break;
      }
    }
    if (any_mine) {
      const uintptr_t key = CurrentThreadKey();
      ThreadSlot* slot = FindThreadSlotReadOnly(key);
      if (!slot || !slot->in_hardener) {
        if (!slot) {
          slot = GetOrCreateThreadSlot(key);
        }
        for (unsigned i = 0u; i < num_to_be_freed; ++i) {
          void* p = UNSAFE_BUFFERS(to_be_freed[i]);
          if (ActiveHardenerOwns(p)) {
            ScopedReentrancyGuard guard(slot);
            if (g_state.allocator) {
              g_state.allocator->Free(p);
            }
          } else if (p) {
            g_allocator_dispatch.next->free_function(p, context);
          }
        }
        return;
      }
    }
  }
  MUSTTAIL return g_allocator_dispatch.next->batch_free_function(
      to_be_freed, num_to_be_freed, context);
}

void TryFreeDefaultFn(void* ptr, void* context) {
  if (TryFreeHardened(ptr)) {
    return;
  }
  MUSTTAIL return g_allocator_dispatch.next->try_free_default_function(ptr,
                                                                       context);
}

void* AlignedReallocFn(void* address,
                       size_t size,
                       size_t alignment,
                       allocator_shim::AllocToken alloc_token,
                       void* context) {
  if (std::optional<void*> result =
          TryReallocHardened(address, size, alignment, /*crash_on_oom=*/true,
                             alloc_token, context)) {
    return *result;
  }
  MUSTTAIL return g_allocator_dispatch.next->aligned_realloc_function(
      address, size, alignment, alloc_token, context);
}

void* AlignedReallocUncheckedFn(void* address,
                                size_t size,
                                size_t alignment,
                                allocator_shim::AllocToken alloc_token,
                                void* context) {
  if (std::optional<void*> result =
          TryReallocHardened(address, size, alignment, /*crash_on_oom=*/false,
                             alloc_token, context)) {
    return *result;
  }
  MUSTTAIL return g_allocator_dispatch.next->aligned_realloc_unchecked_function(
      address, size, alignment, alloc_token, context);
}

void AlignedFreeFn(void* address, void* context) {
  if (TryFreeHardened(address)) {
    return;
  }
  MUSTTAIL return g_allocator_dispatch.next->aligned_free_function(address,
                                                                   context);
}

constexpr allocator_shim::AllocatorDispatch kInitialAllocatorDispatch = {
    &AllocFn,
    &AllocUncheckedFn,
    &AllocZeroInitializedFn,
    &AllocZeroInitializedUncheckedFn,
    &AllocAlignedFn,
    &AllocAlignedUncheckedFn,
    &ReallocFn,
    &ReallocUncheckedFn,
    &FreeFn,
    &FreeWithSizeFn,
    &FreeWithAlignmentFn,
    &FreeWithSizeAndAlignmentFn,
    &GetSizeEstimateFn,
    /*good_size_function=*/nullptr,
    &ClaimedAddressFn,
    /*batch_malloc_function=*/nullptr,
    &BatchFreeFn,
    &TryFreeDefaultFn,
    /*aligned_malloc_function=*/nullptr,
    /*aligned_malloc_unchecked_function=*/nullptr,
    /*aligned_calloc_unchecked_function=*/nullptr,
    &AlignedReallocFn,
    &AlignedReallocUncheckedFn,
    &AlignedFreeFn,
    /*next=*/nullptr,
};

constinit allocator_shim::AllocatorDispatch g_allocator_dispatch =
    kInitialAllocatorDispatch;

bool InstallHardener(size_t max_map_count) {
  if (g_state.initialized.exchange(true, std::memory_order_acq_rel)) {
    return g_state.active.load(std::memory_order_acquire);
  }
  EnsureCrashKeysAllocated();

  if (g_state.gpu_main_tid.load(std::memory_order_relaxed) == 0) {
    g_state.gpu_main_tid.store(static_cast<pid_t>(syscall(SYS_gettid)),
                               std::memory_order_relaxed);
  }
  if (pthread_key_create(&g_state.thread_cleanup_key, &OnThreadExit) == 0) {
    g_state.thread_cleanup_key_valid.store(true, std::memory_order_release);
  }
  if (ThreadSlot* slot = GetOrCreateThreadSlot(CurrentThreadKey())) {
    slot->thread_class = kThreadChrome;
  }

  GuardedPageAllocator::ScopedPtr allocator = GuardedPageAllocator::Create(
      GuardedPageAllocator::ConfigForMaxMapCount(max_map_count));
  if (!allocator) {
    if (g_state.thread_cleanup_key_valid.exchange(false,
                                                  std::memory_order_acq_rel)) {
      pthread_key_delete(g_state.thread_cleanup_key);
    }
    g_state.initialized.store(false, std::memory_order_release);
    return false;
  }

  base::debug::SetCrashKeyString(g_crash_keys.mode, "linux:guarded_pages");
  base::debug::SetCrashKeyString(g_crash_keys.pools,
                                 allocator->FormatPoolBounds());
  base::debug::ClearCrashKeyString(g_crash_keys.violation);

  g_state.allocator = allocator.release();
  g_state.last_overflow_count.store(0u, std::memory_order_relaxed);
  g_state.has_ever_allocated.store(false, std::memory_order_relaxed);

  g_allocator_dispatch = kInitialAllocatorDispatch;
  allocator_shim::InsertAllocatorDispatch(&g_allocator_dispatch);
  g_state.active.store(true, std::memory_order_release);
  DVLOG(1) << "LinuxShaderCompilerHardening active (max_map_count="
           << max_map_count << ")";
  return true;
}

#endif  // LINUX_SHADER_HARDENER_SUPPORTED

}  // namespace

void PrepareLinuxShaderCompilerHardeningPreSandbox() {
#if LINUX_SHADER_HARDENER_SUPPORTED
  if (std::optional<size_t> max_map_count = ReadKernelMaxMapCount()) {
    g_state.cached_max_map_count.store(*max_map_count,
                                       std::memory_order_relaxed);
    g_state.max_map_count_read.store(true, std::memory_order_relaxed);
  } else {
    g_state.cached_max_map_count.store(kDefaultMaxMapCount,
                                       std::memory_order_relaxed);
    g_state.max_map_count_read.store(false, std::memory_order_relaxed);
  }
  g_state.gpu_main_tid.store(static_cast<pid_t>(syscall(SYS_gettid)),
                             std::memory_order_relaxed);
#endif
}

void InitializeLinuxShaderCompilerHardening(bool is_software_renderer) {
  if (is_software_renderer) {
    base::UmaHistogramEnumeration(
        "GPU.Linux.ShaderCompilerHardener.InitResult",
        LinuxShaderCompilerHardenerInitResult::kSkippedSoftwareRenderer);
    return;
  }

#if !LINUX_SHADER_HARDENER_SUPPORTED
  base::UmaHistogramEnumeration(
      "GPU.Linux.ShaderCompilerHardener.InitResult",
      LinuxShaderCompilerHardenerInitResult::kSkippedUnsupportedBuild);
#else
  const size_t max_map_count =
      g_state.cached_max_map_count.load(std::memory_order_relaxed);
  if (g_state.max_map_count_read.load(std::memory_order_relaxed)) {
    base::UmaHistogramCustomCounts(
        "GPU.Linux.ShaderCompilerHardener.VmMaxMapCount",
        base::saturated_cast<int>(max_map_count), 1, 2000000, 50);
  }

  if (!base::FeatureList::IsEnabled(features::kLinuxShaderCompilerHardening)) {
    base::UmaHistogramEnumeration(
        "GPU.Linux.ShaderCompilerHardener.InitResult",
        LinuxShaderCompilerHardenerInitResult::kDisabledByFeature);
    return;
  }

  if (!InstallHardener(max_map_count)) {
    base::UmaHistogramEnumeration(
        "GPU.Linux.ShaderCompilerHardener.InitResult",
        LinuxShaderCompilerHardenerInitResult::kInitFailed);
    return;
  }

  base::UmaHistogramEnumeration(
      "GPU.Linux.ShaderCompilerHardener.InitResult",
      LinuxShaderCompilerHardenerInitResult::kEnabled);
#endif
}

bool IsLinuxShaderCompilerHardeningActive() {
#if LINUX_SHADER_HARDENER_SUPPORTED
  return g_state.active.load(std::memory_order_acquire);
#else
  return false;
#endif
}

LinuxShaderCompilerHardenerStats GetLinuxShaderCompilerHardenerStats() {
#if LINUX_SHADER_HARDENER_SUPPORTED
  if (!g_state.active.load(std::memory_order_acquire) || !g_state.allocator) {
    return {};
  }
  ScopedReentrancyGuard guard(GetOrCreateThreadSlot(CurrentThreadKey()));
  return g_state.allocator->GetStats();
#else
  return {};
#endif
}

#if LINUX_SHADER_HARDENER_SUPPORTED
namespace {

void OnAllShaderCompilesIdle(ThreadSlot* slot) {
  if ((slot && slot->in_hardener) ||
      !g_state.active.load(std::memory_order_acquire) || !g_state.allocator) {
    return;
  }
  LinuxShaderCompilerHardenerStats stats;
  {
    ScopedReentrancyGuard guard(slot);
    g_state.allocator->OnCompileScopeExit();
    stats = g_state.allocator->GetStats();
  }
  DVLOG(2) << "LinuxShaderCompilerHardening scope exit: allocs="
           << stats.total_allocs << " frees=" << stats.total_frees
           << " live=" << stats.live_allocs
           << " overflow=" << stats.overflow_allocs
           << " sweeps=" << stats.canary_sweeps;

  // Monotonic CAS watermark for per-scope UMA telemetry; relaxed ordering
  // suffices because no other shared memory depends on `last_overflow_count`.
  bool overflowed = false;
  uint64_t prev_overflow =
      g_state.last_overflow_count.load(std::memory_order_relaxed);
  while (stats.overflow_allocs > prev_overflow) {
    if (g_state.last_overflow_count.compare_exchange_weak(
            prev_overflow, stats.overflow_allocs, std::memory_order_relaxed,
            std::memory_order_relaxed)) {
      overflowed = true;
      break;
    }
  }
  const auto usage =
      overflowed
          ? LinuxShaderCompilerHardenerCompilePoolUsage::kGuardedPoolOverflowed
          : LinuxShaderCompilerHardenerCompilePoolUsage::kGuardedPoolOnly;
  base::UmaHistogramEnumeration(
      "GPU.Linux.ShaderCompilerHardener.CompilePoolUsage", usage);
}

}  // namespace
#endif  // LINUX_SHADER_HARDENER_SUPPORTED

ScopedLinuxShaderCompileGuard::ScopedLinuxShaderCompileGuard(bool activate) {
#if LINUX_SHADER_HARDENER_SUPPORTED
  if (!activate || !g_state.active.load(std::memory_order_acquire)) {
    return;
  }
  ThreadSlot* slot = GetOrCreateThreadSlot(CurrentThreadKey());
  if (!slot) {
    return;
  }
  active_ = true;
  slot->compile_depth++;
  g_state.active_shader_compiles.fetch_add(1, std::memory_order_acq_rel);
#else
  (void)activate;
#endif
}

ScopedLinuxShaderCompileGuard::~ScopedLinuxShaderCompileGuard() {
#if LINUX_SHADER_HARDENER_SUPPORTED
  if (!active_) {
    return;
  }
  ThreadSlot* slot = FindThreadSlotReadOnly(CurrentThreadKey());
  const int32_t prev_depth = slot ? (slot->compile_depth--) : 0;
  const int32_t prev_global =
      g_state.active_shader_compiles.fetch_sub(1, std::memory_order_acq_rel);
  if (prev_depth == 1 && prev_global == 1) {
    OnAllShaderCompilesIdle(slot);
  }
#else
  (void)active_;
#endif
}

ScopedAsyncLinuxShaderCompile::ScopedAsyncLinuxShaderCompile(bool activate) {
#if LINUX_SHADER_HARDENER_SUPPORTED
  if (!activate || !g_state.active.load(std::memory_order_acquire)) {
    return;
  }
  active_ = true;
  g_state.active_shader_compiles.fetch_add(1, std::memory_order_acq_rel);
#else
  (void)activate;
#endif
}

ScopedAsyncLinuxShaderCompile::ScopedAsyncLinuxShaderCompile(
    ScopedAsyncLinuxShaderCompile&& other) noexcept
    : active_(std::exchange(other.active_, false)) {}

ScopedAsyncLinuxShaderCompile& ScopedAsyncLinuxShaderCompile::operator=(
    ScopedAsyncLinuxShaderCompile&& other) noexcept {
  if (this != &other) {
    Reset();
    active_ = std::exchange(other.active_, false);
  }
  return *this;
}

ScopedAsyncLinuxShaderCompile::~ScopedAsyncLinuxShaderCompile() {
  Reset();
}

void ScopedAsyncLinuxShaderCompile::Reset() {
#if LINUX_SHADER_HARDENER_SUPPORTED
  if (!active_) {
    return;
  }
  active_ = false;
  const int32_t prev_global =
      g_state.active_shader_compiles.fetch_sub(1, std::memory_order_acq_rel);
  if (prev_global == 1) {
    OnAllShaderCompilesIdle(FindThreadSlotReadOnly(CurrentThreadKey()));
  }
#else
  active_ = false;
#endif
}

bool InstallLinuxShaderHardenerForTesting() {
#if LINUX_SHADER_HARDENER_SUPPORTED
  return InstallHardener(kDefaultMaxMapCount);
#else
  return false;
#endif
}

void UninstallLinuxShaderHardenerForTesting() {
#if LINUX_SHADER_HARDENER_SUPPORTED
  if (!g_state.initialized.load(std::memory_order_acquire)) {
    return;
  }
  g_state.active.store(false, std::memory_order_release);
  allocator_shim::RemoveAllocatorDispatchForTesting(  // IN-TEST
      &g_allocator_dispatch);
  if (g_state.thread_cleanup_key_valid.exchange(false,
                                                std::memory_order_acq_rel)) {
    pthread_key_delete(g_state.thread_cleanup_key);
  }
  if (g_state.allocator) {
    GuardedPageAllocator::Destroy(g_state.allocator);
    g_state.allocator = nullptr;
  }
  g_state.has_ever_allocated.store(false, std::memory_order_relaxed);
  g_state.active_shader_compiles.store(0, std::memory_order_relaxed);
  g_state.last_overflow_count.store(0u, std::memory_order_relaxed);
  g_state.initialized.store(false, std::memory_order_release);
  for (ThreadSlot& slot : g_thread_slots) {
    slot.compile_depth = 0;
    slot.in_hardener = false;
    slot.thread_class = kThreadUnknown;
    slot.recheck_count = 0u;
    slot.thread_key.store(kEmptyThreadKey, std::memory_order_release);
  }
#endif
}

int ClassifyThreadNameForTesting(const char* thread_name,
                                 bool is_gpu_main_thread) {
  return static_cast<int>(ClassifyThreadName(
      thread_name ? std::string_view(thread_name) : std::string_view(),
      is_gpu_main_thread));
}

}  // namespace gl
