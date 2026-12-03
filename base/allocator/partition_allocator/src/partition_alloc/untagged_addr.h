// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_UNTAGGED_ADDR_H_
#define PARTITION_ALLOC_UNTAGGED_ADDR_H_

// Pure register-level pointer tag specs, `UntaggedAddr`, and tag-stripping
// helpers. Kept free of MTE runtime/tag-RAM exports so widely included headers
// (`raw_ptr`, `partition_address_space.h`) stay lightweight.

#include <cstddef>
#include <cstdint>

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_config.h"

namespace partition_alloc {

namespace tagging {

// Arm64 Top-Byte Ignore (TBI): bits [63:56].
inline constexpr size_t kTopByteShift = 56;
inline constexpr size_t kNumTopByteBits = 8;
inline constexpr uint64_t kTopByteMask = ((uint64_t{1} << kNumTopByteBits) - 1)
                                         << kTopByteShift;

// Armv8.5-A MTE: 4-bit logical tag in bits [59:56].
inline constexpr size_t kMteTagShift = 56;
inline constexpr size_t kNumMteTagBits = 4;
inline constexpr uint8_t kMteTagValueMask =
    static_cast<uint8_t>((uint32_t{1} << kNumMteTagBits) - 1);
inline constexpr uint64_t kMteTagMask = static_cast<uint64_t>(kMteTagValueMask)
                                        << kMteTagShift;

static_assert(kTopByteMask == 0xff00000000000000ULL);
static_assert(kMteTagValueMask == 0x0f);
static_assert(kMteTagMask == 0x0f00000000000000ULL);

// Parameterizes pointer tag shift, width, and strip mask.
template <size_t kShift,
          size_t kBits,
          uint64_t kStrip =
              (kBits == 0 ? uint64_t{0}
                          : (((uint64_t{1} << kBits) - 1) << kShift))>
struct TagSpec {
  static_assert(kBits <= 8, "Tag must fit in uint8_t");
  static_assert(kBits == 0 || kShift + kBits <= 64,
                "Tag bits must fit within a 64-bit address");

  static constexpr size_t kTagShift = kShift;
  static constexpr size_t kNumTagBits = kBits;
  static constexpr uint8_t kTagValueMask =
      kBits == 0 ? uint8_t{0}
                 : static_cast<uint8_t>((uint32_t{1} << kBits) - 1);
  static constexpr uint64_t kTagMask =
      kBits == 0 ? uint64_t{0} : (uint64_t{kTagValueMask} << kShift);
  static constexpr uint64_t kStripMask = kStrip;
  static constexpr uint64_t kUntagMask = ~kStripMask;

  static_assert((kTagMask & kStripMask) == kTagMask,
                "kStripMask must cover all kTagMask bits");

  [[nodiscard]] PA_ALWAYS_INLINE static constexpr uint8_t Extract(
      uint64_t address) {
    if constexpr (kNumTagBits == 0) {
      return 0;
    } else {
      return static_cast<uint8_t>((address >> kTagShift) & kTagValueMask);
    }
  }

  [[nodiscard]] PA_ALWAYS_INLINE static constexpr uint64_t Strip(
      uint64_t address) {
    if constexpr (kStripMask == 0) {
      return address;
    } else {
      return address & kUntagMask;
    }
  }

  [[nodiscard]] PA_ALWAYS_INLINE static constexpr uint64_t Attach(
      uint64_t untagged_address,
      uint8_t tag) {
    if constexpr (kNumTagBits == 0) {
      PA_DCHECK((tag & ~kMteTagValueMask) == 0);
      return untagged_address;
    } else {
      PA_DCHECK((untagged_address & kStripMask) == 0);
      PA_DCHECK((tag & ~kTagValueMask) == 0);
      return untagged_address | (static_cast<uint64_t>(tag) << kTagShift);
    }
  }
};

using MteTagSpec = TagSpec<kMteTagShift, kNumMteTagBits, kTopByteMask>;
using NoTagSpec = TagSpec<0, 0, 0>;

// Populates bits [59:56] of `SlotStart` and compressed pool offsets in x86-64
// DCHECK builds to catch unstripped uses (see `tagging.h` for details).
#if !PA_BUILDFLAG(HAS_MEMORY_TAGGING) && PA_BUILDFLAG(PA_ARCH_CPU_X86_64) && \
    PA_BUILDFLAG(DCHECKS_ARE_ON) &&                                          \
    !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
#define PA_X86_DCHECK_POISON_TOP_BYTE 1
#else
#define PA_X86_DCHECK_POISON_TOP_BYTE 0
#endif

inline constexpr uint8_t kX86DcheckPoisonTag = 0x0a;

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
using ActiveTagSpec = MteTagSpec;
#else
using ActiveTagSpec = NoTagSpec;
#endif

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING) || PA_X86_DCHECK_POISON_TOP_BYTE
using SlotTagSpec = MteTagSpec;
#else
using SlotTagSpec = NoTagSpec;
#endif

// Address with pointer tag bits stripped. Standard-layout aggregate so MSVC x64
// returns it in `%rax` rather than via `sret`.
template <typename Spec>
class BasicUntaggedAddr {
 public:
  uintptr_t address_ = 0;

  // Wraps an integer address known to be untagged; DCHECKs top-byte/strip bits.
  [[nodiscard]] PA_ALWAYS_INLINE static constexpr BasicUntaggedAddr
  FromUntaggedValue(uintptr_t address) {
#if PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) && !PA_BUILDFLAG(IS_HWASAN)
    PA_DCHECK((address & (kTopByteMask | Spec::kStripMask)) == 0);
#else
    PA_DCHECK((address & Spec::kStripMask) == 0);
#endif
    return BasicUntaggedAddr{address};
  }

  PA_ALWAYS_INLINE explicit constexpr operator bool() const {
    return address_ != 0;
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr uintptr_t value() const {
    return address_;
  }

  // Attaches `tag` in register bits (no memory access); canonical on
  // `NoTagSpec`.
  template <typename T = void>
  [[nodiscard]] PA_ALWAYS_INLINE T* WithTag(uint8_t tag) const {
    return reinterpret_cast<T*>(
        static_cast<uintptr_t>(Spec::Attach(address_, tag)));
  }

  // Defined inline in `tagging.h` (`LDG` on MTE hardware).
  template <typename T = void>
  [[nodiscard]] PA_ALWAYS_INLINE T* LoadTagFromMemory() const;

  [[nodiscard]] PA_ALWAYS_INLINE constexpr BasicUntaggedAddr operator+(
      uintptr_t delta) const {
    return BasicUntaggedAddr{address_ + delta};
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr BasicUntaggedAddr operator-(
      uintptr_t delta) const {
    return BasicUntaggedAddr{address_ - delta};
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr ptrdiff_t operator-(
      BasicUntaggedAddr other) const {
    return static_cast<ptrdiff_t>(address_ - other.address_);
  }

  PA_ALWAYS_INLINE constexpr bool operator==(BasicUntaggedAddr other) const {
    return address_ == other.address_;
  }
  PA_ALWAYS_INLINE constexpr bool operator<(BasicUntaggedAddr other) const {
    return address_ < other.address_;
  }
  PA_ALWAYS_INLINE constexpr bool operator<=(BasicUntaggedAddr other) const {
    return address_ <= other.address_;
  }
  PA_ALWAYS_INLINE constexpr bool operator>(BasicUntaggedAddr other) const {
    return address_ > other.address_;
  }
  PA_ALWAYS_INLINE constexpr bool operator>=(BasicUntaggedAddr other) const {
    return address_ >= other.address_;
  }
};

using UntaggedAddr = BasicUntaggedAddr<ActiveTagSpec>;

static_assert(sizeof(UntaggedAddr) == sizeof(void*));
static_assert(__is_trivially_copyable(UntaggedAddr));
static_assert(__is_trivially_destructible(UntaggedAddr));
static_assert(__is_standard_layout(UntaggedAddr));
static_assert(__is_aggregate(UntaggedAddr));

template <typename Spec = ActiveTagSpec>
struct BasicAddressAndTag {
  BasicUntaggedAddr<Spec> address = {};
  uint8_t tag = 0;

  PA_ALWAYS_INLINE constexpr bool operator==(const BasicAddressAndTag&) const =
      default;
};

using AddressAndTag = BasicAddressAndTag<ActiveTagSpec>;

// Register-only tag extraction (no MTE tag RAM access).
template <typename Spec = ActiveTagSpec>
[[nodiscard]] PA_ALWAYS_INLINE constexpr uint8_t ExtractTag(uintptr_t address) {
  return Spec::Extract(address);
}

template <typename Spec = ActiveTagSpec, typename T>
[[nodiscard]] PA_ALWAYS_INLINE uint8_t ExtractTag(T* ptr) {
  return Spec::Extract(reinterpret_cast<uintptr_t>(ptr));
}

// Total tag-stripping projection (accepts sentinels like `-1` without DCHECK).
template <typename Spec = ActiveTagSpec>
[[nodiscard]] PA_ALWAYS_INLINE constexpr BasicUntaggedAddr<Spec> StripTag(
    uintptr_t address) {
  return BasicUntaggedAddr<Spec>{static_cast<uintptr_t>(Spec::Strip(address))};
}

template <typename Spec = ActiveTagSpec, typename T>
[[nodiscard]] PA_ALWAYS_INLINE constexpr BasicUntaggedAddr<Spec> StripTag(
    T* ptr) {
  return StripTag<Spec>(reinterpret_cast<uintptr_t>(ptr));
}

[[nodiscard]] PA_ALWAYS_INLINE constexpr UntaggedAddr StripTag(std::nullptr_t) {
  return UntaggedAddr{};
}

template <typename Spec = ActiveTagSpec>
[[nodiscard]] PA_ALWAYS_INLINE constexpr BasicAddressAndTag<Spec> SplitTag(
    uintptr_t tagged_address) {
  return BasicAddressAndTag<Spec>{
      .address = StripTag<Spec>(tagged_address),
      .tag = ExtractTag<Spec>(tagged_address),
  };
}

template <typename Spec = ActiveTagSpec, typename T>
[[nodiscard]] PA_ALWAYS_INLINE BasicAddressAndTag<Spec> SplitTag(T* ptr) {
  return SplitTag<Spec>(reinterpret_cast<uintptr_t>(ptr));
}

}  // namespace tagging

namespace internal {

using tagging::UntaggedAddr;

}  // namespace internal

// Public scalar helper returning `uintptr_t`; internal code prefers `StripTag`.
template <typename T>
PA_ALWAYS_INLINE constexpr uintptr_t UntagPtr(T* ptr) {
  return tagging::StripTag(ptr).value();
}
PA_ALWAYS_INLINE constexpr uintptr_t UntagPtr(std::nullptr_t) {
  return 0;
}

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_UNTAGGED_ADDR_H_
