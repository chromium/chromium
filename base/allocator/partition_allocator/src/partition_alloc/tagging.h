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
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/untagged_addr.h"

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)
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

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)
// Cached result of `CPU::has_mte()`: -1 = uninitialized, 0 = disabled,
// 1 = enabled. `constinit` avoids static-initializer ordering issues during
// early allocator setup and eliminates function-local static guard overhead on
// hot `LoadTagFromMemory()` / `raw_ptr` paths.
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
extern std::atomic<int8_t> g_has_mte_for_apple;
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
bool ResolveHasMteForAppleSlow() noexcept;
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void DisableMemoryTaggingForApple() noexcept;

PA_ALWAYS_INLINE bool HasMteOnApple() noexcept {
  int8_t state = g_has_mte_for_apple.load(std::memory_order_relaxed);
  if (state >= 0) [[likely]] {
    return state != 0;
  }
  return ResolveHasMteForAppleSlow();
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)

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
  PA_ALWAYS_INLINE constexpr bool operator==(TagExclusionMask other) const {
    return mask_ == other.mask_;
  }
};

static_assert(std::is_trivially_copyable_v<TagExclusionMask>);
static_assert(std::is_standard_layout_v<TagExclusionMask>);
static_assert(std::is_aggregate_v<TagExclusionMask>);

namespace internal {

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
uint8_t ChooseRandomTagInternal(uint64_t mask);
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void* AssignTagToMemoryRangeInternal(uintptr_t addr, size_t size, uint8_t tag);
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void* AssignRandomTagToMemoryRangeInternal(uintptr_t addr,
                                           size_t size,
                                           uint64_t mask);
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void* RemaskPointerInternal(void* ptr);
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
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)
  if (!::partition_alloc::internal::HasMteOnApple()) [[likely]] {
    return ptr;
  }
  return RemaskPointerInternal(const_cast<void*>(ptr));
#elif PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  return RemaskPointerInternal(const_cast<void*>(ptr));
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
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(IS_APPLE)
  if (!::partition_alloc::internal::HasMteOnApple()) [[likely]] {
    return ptr;
  }
  return reinterpret_cast<T*>(
      internal::RemaskPointerInternal(const_cast<std::remove_cv_t<T>*>(ptr)));
#elif PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  return reinterpret_cast<T*>(
      internal::RemaskPointerInternal(const_cast<std::remove_cv_t<T>*>(ptr)));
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
  return internal::ChooseRandomTagInternal(exclusion.value());
#else
  return 0;
#endif
}

// Writes `tag` into MTE tag RAM for every 16-byte granule in `[addr, addr +
// size)` (`STG` on MTE hardware) and returns a pointer carrying `tag` (or
// untagged when MTE is unavailable).
[[nodiscard]] PA_ALWAYS_INLINE void* AssignTagToMemoryRange(UntaggedAddr addr,
                                                            size_t size,
                                                            uint8_t tag) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  return internal::AssignTagToMemoryRangeInternal(addr.value(), size, tag);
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
// `[addr, addr + size)` (`IRG` + `STG`), and returns a pointer carrying the
// newly assigned tag.
[[nodiscard]] PA_ALWAYS_INLINE void* AssignRandomTagToMemoryRange(
    UntaggedAddr addr,
    size_t size,
    TagExclusionMask exclusion = TagExclusionMask::Empty()) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  return internal::AssignRandomTagToMemoryRangeInternal(addr.value(), size,
                                                        exclusion.value());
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
