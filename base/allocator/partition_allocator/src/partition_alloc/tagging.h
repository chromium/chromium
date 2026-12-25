// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_TAGGING_H_
#define PARTITION_ALLOC_TAGGING_H_

// Types and primitives for pointer and memory tagging (Armv8.5-A MTE, plus
// parameterized tag layouts via `TagSpec`).

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/partition_alloc_base/bits.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/untagged_addr.h"

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
#include <atomic>
#endif

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_ANDROID)
#include <csignal>
#endif

namespace partition_alloc {

// Enum configures Arm's MTE extension to operate in different modes.
enum class TagViolationReportingMode {
  // Default settings.
  kUndefined,
  // MTE explicitly disabled.
  kDisabled,
  // Precise tag violation reports, higher overhead. Good for unittests
  // and security critical threads.
  kSynchronous,
  // Imprecise tag violation reports (async mode). Lower overhead.
  kAsynchronous,
};

namespace internal {

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
// Process-wide gate set once a PartitionRoot enables hardware MTE. Starts
// false so non-MTE devices and Finch Control groups skip MTE instructions
// inline without out-of-line calls or LDG overhead.
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
extern std::atomic<bool> g_mte_enabled;

#if PA_BUILDFLAG(IS_APPLE)
// Cached `DC GVA` block size in bytes (from `DCZID_EL0`, at least 64 bytes), or
// 0 when `DC GVA` is prohibited at EL0 or not yet initialized.
//
// Currently restricted to Apple platforms: on Pixel 8/9 Cortex cores (X3/X4,
// A715/A720, A510/A520), `DC GVA` has significantly lower tagging throughput
// than `ST2G` (arXiv:2601.11786, Figure 8).
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
extern std::atomic<size_t> g_dc_gva_block_size;

PA_ALWAYS_INLINE size_t GetDcGvaBlockSize() noexcept {
  return g_dc_gva_block_size.load(std::memory_order_relaxed);
}

PA_COMPONENT_EXPORT(PARTITION_ALLOC) void InitializeDcGvaBlockSize() noexcept;
#endif  // PA_BUILDFLAG(IS_APPLE)

PA_ALWAYS_INLINE bool IsMemoryTaggingEnabled() noexcept {
  return g_mte_enabled.load(std::memory_order_relaxed);
}

PA_ALWAYS_INLINE void EnableMemoryTagging() noexcept {
#if PA_BUILDFLAG(IS_APPLE)
  InitializeDcGvaBlockSize();
#endif
  g_mte_enabled.store(true, std::memory_order_relaxed);
}

// RAII helper for unit tests that call tagging primitives directly without
// initializing a PartitionRoot.
class ScopedEnableMemoryTaggingForTesting {
 public:
  explicit ScopedEnableMemoryTaggingForTesting(bool enabled) noexcept
      : previous_(g_mte_enabled.exchange(enabled, std::memory_order_relaxed)) {
#if PA_BUILDFLAG(IS_APPLE)
    if (enabled) {
      InitializeDcGvaBlockSize();
    }
#endif
  }
  ~ScopedEnableMemoryTaggingForTesting() {
    g_mte_enabled.store(previous_, std::memory_order_relaxed);
  }

 private:
  bool previous_;
};
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

}  // namespace internal

namespace tagging {

inline constexpr size_t kMemTagGranuleSize = 16u;

// Bitmask of tags allowed for random generation (`IRG`) in `prctl`
// `PR_SET_TAGGED_ADDR_CTRL`. Bit `t` == 1 allows tag `t` (opposite of
// `TagExclusionMask`, where bit `t` == 1 excludes tag `t`). Tag 0 is reserved
// for untagged pointers, leaving tags 1..15 (`0xfffe`).
inline constexpr unsigned long kPrctlTagAllowList = 0xfffeUL;

// Note on `PA_X86_DCHECK_POISON_TOP_BYTE` (defined in `untagged_addr.h`):
// In x86-64 DCHECK builds without sanitizer overrides, `SlotStart` and
// compressed pool-offset freelists (`PoolOffsetLookup` / `EncodedPoolOffset`)
// use `SlotTagSpec` (`MteTagSpec`) and populate bits [59:56] of non-null values
// with `kX86DcheckPoisonTag`, stripping it when materializing a canonical
// x86-64 pointer (`ToObject()`, `Offset()`, `GetPointer()`, `Decode()`).
//
// Limitations compared to hardware MTE:
// - Raw pointers (`T*`, `void*`, `FreelistEntry*`) must remain canonical on
//   x86-64 so the CPU can dereference them without top-byte ignore.
// - Because `kX86DcheckPoisonTag` is a single constant nibble rather than a
//   per-allocation tag stored in tag RAM, this catches unstripped type/offset
//   bugs rather than temporal stale-tag mismatches across retags.

// Strongly typed exclusion mask for `IRG` / `ChooseRandomTag()` /
// `AssignRandomTagToMemoryRange()`, where a set bit `1 << tag` *excludes* `tag`
// from selection. Kept distinct from raw integers so it cannot be confused with
// `kPrctlTagAllowList` (which has the opposite polarity).
//
// Standard-layout aggregate (no user-declared constructors, public member) so
// MSVC x64 returns it in `%rax` without hidden `sret` stack indirection.
struct TagExclusionMask {
  uint16_t mask_ = 0;

  // Named `Empty()` rather than `None()` because `<X11/X.h>` `#define`s `None`.
  [[nodiscard]] PA_ALWAYS_INLINE static constexpr TagExclusionMask Empty() {
    return TagExclusionMask{0};
  }
  [[nodiscard]] PA_ALWAYS_INLINE static constexpr TagExclusionMask Excluding(
      uint8_t tag) {
    PA_DCHECK((tag & ~kMteTagValueMask) == 0);
    return TagExclusionMask{static_cast<uint16_t>(uint16_t{1} << tag)};
  }
  [[nodiscard]] PA_ALWAYS_INLINE static constexpr TagExclusionMask FromBitmask(
      uint16_t mask) {
    return TagExclusionMask{mask};
  }

  [[nodiscard]] PA_ALWAYS_INLINE constexpr uint16_t value() const {
    return mask_;
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr bool Excludes(uint8_t tag) const {
    PA_DCHECK((tag & ~kMteTagValueMask) == 0);
    return (mask_ & (uint16_t{1} << tag)) != 0;
  }

  [[nodiscard]] PA_ALWAYS_INLINE constexpr TagExclusionMask operator|(
      TagExclusionMask other) const {
    return TagExclusionMask{static_cast<uint16_t>(mask_ | other.mask_)};
  }
  PA_ALWAYS_INLINE constexpr bool operator==(
      const TagExclusionMask& other) const = default;
};

static_assert(std::is_trivially_copyable_v<TagExclusionMask>);
static_assert(std::is_standard_layout_v<TagExclusionMask>);
static_assert(std::is_aggregate_v<TagExclusionMask>);

namespace internal {

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
[[nodiscard]] PA_ALWAYS_INLINE void* RemaskPointerInline(void* ptr) {
  if (!::partition_alloc::internal::IsMemoryTaggingEnabled()) [[likely]] {
    return ptr;
  }
  if (!ptr) [[unlikely]] {
    return nullptr;
  }
  void* result = ptr;
  asm volatile(
      ".arch_extension memtag\n"
      "ldg %0, [%0]"
      : "+r"(result));
  return result;
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

[[nodiscard]] PA_ALWAYS_INLINE constexpr bool CheckTagRegionParameters(
    uintptr_t addr,
    size_t sz) {
  return (addr % kMemTagGranuleSize == 0) && (sz % kMemTagGranuleSize == 0) &&
         sz > 0;
}

// Uncounted memory-tag read used only inside `DCHECK` assertions (such as
// `SlotStart::Check()`) so diagnostic checks do not perturb test `LDG`
// counters.
[[nodiscard]] PA_ALWAYS_INLINE const void* PeekTagFromMemoryForDcheck(
    const void* ptr) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  return RemaskPointerInline(const_cast<void*>(ptr));
#else
  return ptr;
#endif
}

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
PA_COMPONENT_EXPORT(PARTITION_ALLOC) void IncrementTagLoadCountForDcheck();
#endif

}  // namespace internal

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
// Per-thread instrumentation for `LoadTagFromMemory()` (`LDG` on MTE hardware)
// so unit tests can assert that allocation and deallocation fast/slow paths do
// not reintroduce memory tag loads.
PA_COMPONENT_EXPORT(PARTITION_ALLOC) void ResetTagLoadCountForTesting();
[[nodiscard]] PA_COMPONENT_EXPORT(PARTITION_ALLOC) size_t
    GetTagLoadCountForTesting();
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)

// Loads the allocation tag stored in MTE tag RAM for `ptr` (`LDG` on MTE
// hardware) and returns `ptr` carrying that tag in its upper bits.
template <typename T>
[[nodiscard]] PA_ALWAYS_INLINE T* LoadTagFromMemory(T* ptr) {
#if PA_BUILDFLAG(DCHECKS_ARE_ON)
  if (ptr) {
    internal::IncrementTagLoadCountForDcheck();
  }
#endif
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  return reinterpret_cast<T*>(
      internal::RemaskPointerInline(const_cast<std::remove_cv_t<T>*>(ptr)));
#else
  return ptr;
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
}

template <typename Spec>
template <typename T>
PA_ALWAYS_INLINE T* BasicUntaggedAddr<Spec>::LoadTagFromMemory() const {
  static_assert(std::is_same_v<Spec, ActiveTagSpec>,
                "LoadTagFromMemory() loads hardware tags for ActiveTagSpec");
  return ::partition_alloc::tagging::LoadTagFromMemory(
      reinterpret_cast<T*>(address_));
}
// Selects a random non-zero 4-bit MTE tag excluding any tags in `exclusion`
// (and tag 0, which is reserved for untagged memory) via hardware `IRG` without
// writing to MTE tag RAM. Returns 0 when MTE is unavailable.
[[nodiscard]] PA_ALWAYS_INLINE uint8_t
ChooseRandomTag(TagExclusionMask exclusion = TagExclusionMask::Empty()) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  if (!::partition_alloc::internal::IsMemoryTaggingEnabled()) [[unlikely]] {
    return 0;
  }
  // Always exclude tag 0 (reserved for untagged memory), even if the calling
  // thread has not configured `kPrctlTagAllowList` via `prctl` yet.
  uintptr_t zero = 0;
  void* tagged = nullptr;
  const uint64_t effective_mask = exclusion.value() | uint64_t{1};
  asm volatile(
      ".arch_extension memtag\n"
      "irg %0, %1, %2"
      : "=r"(tagged)
      : "r"(zero), "r"(effective_mask));
  return ExtractTag(tagged);
#else
  return 0;
#endif
}

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
// Writes the logical tag in `tagged_addr` to MTE tag RAM across
// `[tagged_addr, tagged_addr + size)` using `DC GVA` (on Apple platforms, when
// permitted by `DCZID_EL0`), `ST2G` (32-byte granule pair), and `STG` (16-byte
// single granule).
PA_ALWAYS_INLINE void SetMemoryTagRange(uintptr_t tagged_addr, size_t size) {
  uintptr_t cur = tagged_addr;
  const uintptr_t end = tagged_addr + size;

#if PA_BUILDFLAG(IS_APPLE)
  // Check the minimum cached block size (64 B) before loading the global so
  // 16/32/48-byte slots skip the load.
  if (size >= 64) {
    const size_t dc_gva_block =
        ::partition_alloc::internal::GetDcGvaBlockSize();
    if (dc_gva_block != 0 && size >= dc_gva_block) {
      // Align `cur` up to `dc_gva_block` using `ST2G` / `STG`.
      const uintptr_t aligned_start =
          ::partition_alloc::internal::base::bits::AlignUp<uintptr_t>(
              cur, dc_gva_block);
      if (aligned_start + dc_gva_block <= end) {
        while (cur + 2 * kMemTagGranuleSize <= aligned_start) {
          asm volatile(
              ".arch_extension memtag\n"
              "st2g %0, [%0]"
              :
              : "r"(cur)
              : "memory");
          cur += 2 * kMemTagGranuleSize;
        }
        if (cur < aligned_start) {
          asm volatile(
              ".arch_extension memtag\n"
              "stg %0, [%0]"
              :
              : "r"(cur)
              : "memory");
          cur += kMemTagGranuleSize;
        }

        // Bulk-tag full `dc_gva_block`-aligned interior blocks via `DC GVA`.
        while (cur + dc_gva_block <= end) {
          asm volatile(
              ".arch_extension memtag\n"
              "dc gva, %0"
              :
              : "r"(cur)
              : "memory");
          cur += dc_gva_block;
        }
      }
    }
  }
#endif  // PA_BUILDFLAG(IS_APPLE)

  // Tag remaining 32-byte pairs via `ST2G`.
  while (cur + 2 * kMemTagGranuleSize <= end) {
    asm volatile(
        ".arch_extension memtag\n"
        "st2g %0, [%0]"
        :
        : "r"(cur)
        : "memory");
    cur += 2 * kMemTagGranuleSize;
  }

  // Tag any trailing 16-byte granule via `STG`.
  if (cur < end) {
    asm volatile(
        ".arch_extension memtag\n"
        "stg %0, [%0]"
        :
        : "r"(cur)
        : "memory");
  }
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

// Writes `tag` into MTE tag RAM for every 16-byte granule in `[addr, addr +
// size)` (`DC GVA` / `ST2G` / `STG` on MTE hardware) and returns a pointer
// carrying `tag` (or untagged when MTE is unavailable).
[[nodiscard]] PA_ALWAYS_INLINE void* AssignTagToMemoryRange(UntaggedAddr addr,
                                                            size_t size,
                                                            uint8_t tag) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  if (!::partition_alloc::internal::IsMemoryTaggingEnabled()) [[unlikely]] {
    PA_DCHECK(internal::CheckTagRegionParameters(addr.value(), size));
    PA_DCHECK((tag & ~kMteTagValueMask) == 0);
    return reinterpret_cast<void*>(addr.value());
  }
  PA_CHECK(internal::CheckTagRegionParameters(addr.value(), size));
  PA_CHECK((tag & ~kMteTagValueMask) == 0);
  const uintptr_t tagged_addr = static_cast<uintptr_t>(MteTagSpec::Attach(
      addr.value(), static_cast<uint8_t>(tag & kMteTagValueMask)));
  SetMemoryTagRange(tagged_addr, size);
  return reinterpret_cast<void*>(tagged_addr);
#else
#if PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)
  PA_DCHECK(internal::CheckTagRegionParameters(addr.value(), size));
#endif
  PA_DCHECK((tag & ~kMteTagValueMask) == 0);
  return addr.WithTag(tag);
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
}

// Randomly selects a non-zero MTE tag (excluding tag 0 and any tags in
// `exclusion`), writes it into MTE tag RAM for every 16-byte granule in
// `[addr, addr + size)` (`IRG` + `DC GVA` / `ST2G` / `STG`), and returns a
// pointer carrying the newly assigned tag.
[[nodiscard]] PA_ALWAYS_INLINE void* AssignRandomTagToMemoryRange(
    UntaggedAddr addr,
    size_t size,
    TagExclusionMask exclusion = TagExclusionMask::Empty()) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  if (!::partition_alloc::internal::IsMemoryTaggingEnabled()) [[unlikely]] {
    PA_DCHECK(internal::CheckTagRegionParameters(addr.value(), size));
    return reinterpret_cast<void*>(addr.value());
  }
  // Randomly tag a region (MTE-enabled systems only). The first 16-byte
  // granule is randomly tagged (always excluding tag 0, reserved for untagged
  // memory), and all granules in the region are assigned that initial tag.
  PA_CHECK(internal::CheckTagRegionParameters(addr.value(), size));
  const uintptr_t addr_val = addr.value();
  const uint64_t effective_mask = exclusion.value() | uint64_t{1};
  uintptr_t tagged_addr = 0;
  asm volatile(
      ".arch_extension memtag\n"
      "irg %0, %1, %2"
      : "=r"(tagged_addr)
      : "r"(addr_val), "r"(effective_mask));
  SetMemoryTagRange(tagged_addr, size);
  return reinterpret_cast<void*>(tagged_addr);
#else
#if PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)
  PA_DCHECK(internal::CheckTagRegionParameters(addr.value(), size));
#endif
  return reinterpret_cast<void*>(addr.value());
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
}
}  // namespace tagging

// Changes the memory tagging mode for the calling thread.
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void ChangeMemoryTaggingModeForCurrentThread(TagViolationReportingMode);

namespace internal {

using tagging::kMemTagGranuleSize;

#if PA_BUILDFLAG(IS_ANDROID)
// Changes the memory tagging mode for all threads in the current process.
// Returns true on success. Most likely reason for failure is because heap
// tagging may not be re-enabled after being disabled.
// https://android.googlesource.com/platform/bionic/+/446b4dde724ee64a336a78188c3c9a15aebca87c/libc/include/malloc.h#235
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
bool ChangeMemoryTaggingModeForAllThreadsPerProcess(TagViolationReportingMode);
#endif

// Gets the memory tagging mode for the calling thread. Returns kUndefined if
// MTE support is not available.
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
TagViolationReportingMode GetMemoryTaggingModeForCurrentThread();
}  // namespace internal

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_ANDROID)
class PA_COMPONENT_EXPORT(PARTITION_ALLOC) PermissiveMte {
 public:
  static void SetEnabled(bool enabled);
  [[nodiscard]] static bool IsEnabled();
  static bool HandleCrash(int signo, siginfo_t* siginfo, ucontext_t* context);

 private:
  static bool enabled_;
};
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_ANDROID)

// Stops MTE tag checking for the current thread while this is alive. This does
// not affect the return value for GetMemoryTaggingModeForCurrentThread().
class [[nodiscard]] PA_COMPONENT_EXPORT(PARTITION_ALLOC)
    SuspendTagCheckingScope final {
 public:
  SuspendTagCheckingScope() noexcept;
  ~SuspendTagCheckingScope();

 private:
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  // Sentinel never produced by mrs tco (non-TCO bits of TCO are RES0).
  static constexpr uint64_t kUnsuspendedTco = ~uint64_t{0};

  // Stores the previous value of the Tag Check Override (TCO) register.
  uint64_t previous_tco_ = kUnsuspendedTco;
#endif
};

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_TAGGING_H_
