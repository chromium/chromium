// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Linux-specific allocator declarations and test hooks for in-process GPU
// driver shader compiler hardening.

#ifndef UI_GL_LINUX_LINUX_SHADER_COMPILER_HARDENER_H_
#define UI_GL_LINUX_LINUX_SHADER_COMPILER_HARDENER_H_

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <memory>
#include <optional>
#include <string>

#include "base/compiler_specific.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "partition_alloc/buildflags.h"
#include "ui/gl/gl_export.h"
#include "ui/gl/shader_compiler_hardening.h"

#if PA_BUILDFLAG(USE_ALLOCATOR_SHIM) && PA_BUILDFLAG(USE_PARTITION_ALLOC) && \
    !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
#include "partition_alloc/partition_alloc.h"
#endif

namespace gl {

#if PA_BUILDFLAG(USE_ALLOCATOR_SHIM) && PA_BUILDFLAG(USE_PARTITION_ALLOC) && \
    !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)

// 3-tier guard-page allocator right-aligning allocations against trailing
// PROT_NONE guard pages.
// - Small (<=4 KiB) and medium (<=64 KiB) tiers map data pages RW lazily once
//   and keep guard pages permanently PROT_NONE (zero steady-state mprotect/mmap
//   syscalls), using 0xFE poison + FIFO quarantine on free.
// - Large (<=4 MiB) tier maps only needed pages on alloc and replaces them with
//   PROT_NONE on free via mmap(MAP_FIXED) to release physical RAM and trap UAF
//   reads immediately.
// - Pool exhaustion, adaptive sampling skips under live pinning pressure
//   (>50% live), >4 MiB sizes, and >page_size alignments overflow to a
//   dedicated BackupRefPtr-enabled PartitionAlloc root (when supported) reusing
//   `AllocFlags::kZeroFill` and `SchedulerLoopQuarantine` (0xEF zapping and
//   randomized eviction).
//
// Thread-safety: arena bounds are immutable after Init(), making
// `PointerIsMine()` and `FormatPoolBounds()` lock-free; tier metadata mutations
// are serialized by `mutex_`.
class GL_EXPORT GuardedPageAllocator {
 public:
  struct Config {
    size_t small_slots = 4096u;  // <= 4 KiB
    size_t medium_slots = 512u;  // <= 64 KiB
    size_t large_slots = 64u;    // <= 4 MiB
  };

  struct GL_EXPORT Deleter {
    void operator()(GuardedPageAllocator* alloc) const { Destroy(alloc); }
  };
  using ScopedPtr = std::unique_ptr<GuardedPageAllocator, Deleter>;

  static Config ConfigForMaxMapCount(size_t max_map_count);
  static ScopedPtr Create(const Config& config);
  static void Destroy(GuardedPageAllocator* alloc);

  GuardedPageAllocator(const GuardedPageAllocator&) = delete;
  GuardedPageAllocator& operator=(const GuardedPageAllocator&) = delete;
  ~GuardedPageAllocator();

  bool PointerIsMine(void* ptr) const;
  void* Alloc(size_t size, size_t alignment = 0u, bool crash_on_oom = true);
  void* Realloc(void* ptr,
                size_t new_size,
                size_t alignment = 0u,
                bool crash_on_oom = true);
  void Free(void* ptr);
  size_t GetSizeEstimate(void* ptr) const;
  void OnCompileScopeExit();
  LinuxShaderCompilerHardenerStats GetStats() const;
  std::string FormatPoolBounds() const;

 private:
  // Fixed-capacity mmap-backed buffer so internal metadata never calls
  // malloc().
  class MmapBuffer {
   public:
    MmapBuffer() = default;
    MmapBuffer(const MmapBuffer&) = delete;
    MmapBuffer& operator=(const MmapBuffer&) = delete;
    ~MmapBuffer();

    bool Init(size_t count,
              size_t elem_size,
              size_t page_size,
              const char* vma_name);
    void Reset();

    void* data() { return data_; }
    const void* data() const { return data_; }
    size_t size() const { return count_; }

   private:
    RAW_PTR_EXCLUSION void* data_ = nullptr;
    size_t count_ = 0u;
    size_t mapped_bytes_ = 0u;
  };

  template <typename T>
  class MmapArray {
   public:
    bool Init(size_t count, size_t page_size, const char* vma_name) {
      return buffer_.Init(count, sizeof(T), page_size, vma_name);
    }
    T& operator[](size_t index) {
      return UNSAFE_BUFFERS(static_cast<T*>(buffer_.data())[index]);
    }
    const T& operator[](size_t index) const {
      return UNSAFE_BUFFERS(static_cast<const T*>(buffer_.data())[index]);
    }
    size_t size() const { return buffer_.size(); }

   private:
    MmapBuffer buffer_;
  };

  // Overflow pool reusing PartitionAlloc's built-in zero-initialization and
  // global SchedulerLoopQuarantine. Thread-safe via PartitionAlloc's locking.
  class PartitionOverflowPool {
   public:
    PartitionOverflowPool();
    PartitionOverflowPool(const PartitionOverflowPool&) = delete;
    PartitionOverflowPool& operator=(const PartitionOverflowPool&) = delete;
    ~PartitionOverflowPool();

    void Init();
    bool EverUsed() const;
    bool PointerIsMine(void* ptr) const;
    void* Alloc(size_t size, size_t alignment, bool crash_on_oom);
    void* Realloc(void* ptr,
                  size_t new_size,
                  size_t alignment,
                  bool crash_on_oom);
    void Free(void* ptr);
    size_t GetSizeEstimate(void* ptr) const;
    uint64_t total_allocs() const {
      return total_allocs_.load(std::memory_order_relaxed);
    }
    uint64_t total_frees() const {
      return total_frees_.load(std::memory_order_relaxed);
    }

   private:
    partition_alloc::PartitionAllocator allocator_;
    std::atomic<bool> ever_used_ = false;
    std::atomic<uint64_t> live_allocs_ = 0u;
    std::atomic<uint64_t> total_allocs_ = 0u;
    std::atomic<uint64_t> total_frees_ = 0u;
  };

  enum class SlotState : uint8_t {
    kFree = 0,
    kAllocated = 1,
    kQuarantined = 2,
  };

  struct SlotMeta {
    uintptr_t user_addr = 0u;
    uintptr_t rw_start = 0u;
    size_t rw_len = 0u;
    size_t requested_size = 0u;
    SlotState state = SlotState::kFree;
    bool mapped_rw = false;
    bool needs_zero = false;
  };

  // Contiguous PROT_NONE arena laid out as [guard][data_0][guard][data_1]...
  struct Tier {
    Tier();
    Tier(const Tier&) = delete;
    Tier& operator=(const Tier&) = delete;
    ~Tier();

    bool Init(size_t count,
              size_t max_pages,
              size_t tier_page_size,
              const char* vma_name);
    ALWAYS_INLINE bool Contains(uintptr_t addr) const {
      return arena_base != 0u && (addr - arena_base) < arena_len;
    }
    size_t SlotIndexForAddr(uintptr_t addr) const;
    uintptr_t SlotDataStart(size_t idx) const;
    uintptr_t TrailingGuardAddr(size_t idx) const;
    bool ShouldSampleAllocation();

    uintptr_t arena_base = 0u;
    size_t arena_len = 0u;
    size_t page_size = 0u;
    size_t max_data_pages = 0u;
    size_t stride_bytes = 0u;
    size_t num_slots = 0u;

    MmapArray<SlotMeta> slots;
    MmapArray<uint32_t> fifo;
    size_t fifo_head = 0u;
    size_t fifo_count = 0u;
    size_t live_count = 0u;
    uint64_t sample_prng_state = 0x9e3779b97f4a7c15ULL;
    uint32_t sample_countdown = 0u;
  };

  struct SlotMappingLayout {
    uintptr_t rw_start = 0u;
    size_t rw_len = 0u;
    uintptr_t user_addr = 0u;
  };

  GuardedPageAllocator();
  bool Init(const Config& config);

  static size_t ComputeEffectiveAlignment(size_t size,
                                          size_t requested_alignment);
  static void WriteSlotCanaries(const SlotMeta& meta, uintptr_t trailing_guard);
  static void VerifySlotCanaries(const SlotMeta& meta,
                                 uintptr_t trailing_guard);

  std::optional<SlotMappingLayout> PrepareDynamicTierSlotLocked(
      uintptr_t trailing_guard,
      size_t alloc_size,
      size_t effective_alignment);
  std::optional<SlotMappingLayout> PrepareStaticTierSlotLocked(
      const Tier& tier,
      SlotMeta& meta,
      uintptr_t data_start,
      uintptr_t trailing_guard,
      size_t alloc_size,
      size_t effective_alignment);
  void* AllocFromTierLocked(Tier& tier,
                            uint32_t tier_idx,
                            size_t requested_size,
                            size_t alloc_size,
                            size_t effective_alignment);
  Tier* FindTierForAddr(uintptr_t addr);
  const Tier* FindTierForAddr(uintptr_t addr) const;
  void FreeLargeTierSlotLocked(Tier& tier, size_t idx, SlotMeta& meta);
  void FreeInTierLocked(Tier& tier, uintptr_t addr);

  const size_t page_size_;
  mutable pthread_mutex_t mutex_ = PTHREAD_MUTEX_INITIALIZER;
  Tier small_tier_;
  Tier medium_tier_;
  Tier large_tier_;
  MmapArray<uint32_t> recent_slots_;
  size_t recent_slots_count_ = 0u;
  MmapArray<uint32_t> recent_freed_slots_;
  size_t recent_freed_count_ = 0u;
  PartitionOverflowPool overflow_pool_;
  LinuxShaderCompilerHardenerStats stats_;
};

#endif  // USE_ALLOCATOR_SHIM && USE_PARTITION_ALLOC &&
        // !MEMORY_TOOL_REPLACES_ALLOCATOR

// Installs the global allocator_shim dispatch for a single test.
GL_EXPORT bool InstallLinuxShaderHardenerForTesting();

// Removes the global allocator_shim dispatch and destroys the test allocator.
GL_EXPORT void UninstallLinuxShaderHardenerForTesting();

// Classifies `thread_name` using the hardener's thread policy (`thread_name`
// may be null). Returns: 2 = dedicated shader thread, 1 = driver worker,
// 0 = unknown, -1 = Chromium infrastructure thread.
GL_EXPORT int ClassifyThreadNameForTesting(const char* thread_name,
                                           bool is_gpu_main_thread);

}  // namespace gl

#endif  // UI_GL_LINUX_LINUX_SHADER_COMPILER_HARDENER_H_
