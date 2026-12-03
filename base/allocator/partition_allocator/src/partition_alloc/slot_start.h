// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file defines wrapper types for memory addresses that represent the start
// of a memory slot or slot span. These types (`SlotSpanStart`, `SlotStart`,
// `UntaggedSlotStart`) provide a more type-safe way to handle memory addresses
// within PartitionAlloc, especially considering Memory Tagging Extension (MTE).

#ifndef PARTITION_ALLOC_SLOT_START_H_
#define PARTITION_ALLOC_SLOT_START_H_

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_dcheck_helper.h"
#include "partition_alloc/tagging.h"

namespace partition_alloc {

class PartitionRoot;
class SlotStart;
class UntaggedSlotStart;

namespace internal {

class SlotSpanStart;

}  // namespace internal

// Note on Aggregate Layout for SlotSpanStart, SlotStart, and UntaggedSlotStart:
// These classes intentionally have a single public data member and no
// user-declared constructors so that they remain standard-layout aggregate
// types (verified by static_assert below).
//
// Under the MSVC x64 ABI (unlike System V AMD64), user-defined types (even if
// <= 8 bytes) are only returned in the %rax register if they have no
// user-declared constructors and no private or protected non-static data
// members. If any user-declared constructor or private non-static member is
// added, MSVC classifies the type as a non-aggregate and forces a hidden return
// pointer in %rcx (sret). That shifts all caller arguments by one register and
// forces stack buffer allocation, memory store, and memory reload on every
// function return.

// Represents an address of a slot span start.
// A slot span start is always also a slot start. This type is MTE-untagged.
// It can be safely converted to `UntaggedSlotStart` or `tagging::UntaggedAddr`.
class internal::SlotSpanStart {
 public:
  uintptr_t address_ = 0;

  PA_ALWAYS_INLINE explicit constexpr operator bool() const {
    return address_ != 0;
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr uintptr_t value() const {
    return address_;
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr tagging::UntaggedAddr
  AsUntaggedAddr() const {
    return tagging::UntaggedAddr::FromUntaggedValue(address_);
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr ptrdiff_t offset(
      uintptr_t other) const {
    return static_cast<ptrdiff_t>(other - address_);
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr ptrdiff_t offset(
      tagging::UntaggedAddr other) const {
    return offset(other.value());
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr ptrdiff_t offset(
      UntaggedSlotStart other) const;

  [[nodiscard]] PA_ALWAYS_INLINE constexpr UntaggedSlotStart AsSlotStart()
      const;
  [[nodiscard]] PA_ALWAYS_INLINE constexpr UntaggedSlotStart GetNthSlotStart(
      size_t n,
      size_t slot_size) const;

  PA_ALWAYS_INLINE constexpr bool operator==(SlotSpanStart other) const {
    return value() == other.value();
  }
  PA_ALWAYS_INLINE constexpr bool operator==(uintptr_t other) const {
    return value() == other;
  }
};

static_assert(sizeof(internal::SlotSpanStart) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<internal::SlotSpanStart>);
static_assert(std::is_trivially_destructible_v<internal::SlotSpanStart>);
static_assert(std::is_standard_layout_v<internal::SlotSpanStart>);
static_assert(std::is_aggregate_v<internal::SlotSpanStart>);

// Represents an address of a slot start, MTE-tagged.
//
// Unlike `UntaggedSlotStart`, `SlotStart` intentionally provides no `.value()`
// or `uintptr_t` comparison operators so a tagged slot address cannot leak into
// untagged `uintptr_t` math. Convert to a dereferenceable pointer via
// `ToObject()` / `Offset()`, or strip the tag explicitly via `StripTag()`.
//
// NOTE: Must remain an aggregate type (see note above internal::SlotSpanStart)
// to be returned in %rax under MSVC x64 ABI without hidden pointer (sret).
class SlotStart {
 public:
  uintptr_t tagged_address_ = 0;

  // `SlotStart::Checked()` may perform runtime checks to confirm that it is
  // indeed a slot start (and in DCHECK builds with MTE, that its pointer tag
  // matches memory). Prefer this variant for untrusted input or payload which
  // can be corrupted by Use-after-Free etc. `SlotStart::Unchecked()` has no
  // check at all and is faster.
  [[nodiscard]] static SlotStart Checked(uintptr_t tagged_address,
                                         const PartitionRoot* root) {
    SlotStart ret = Unchecked(tagged_address);
    ret.Check(root);
    return ret;
  }
  [[nodiscard]] PA_ALWAYS_INLINE static SlotStart Checked(
      void* ptr,
      const PartitionRoot* root) {
    return Checked(reinterpret_cast<uintptr_t>(ptr), root);
  }
  [[nodiscard]] PA_ALWAYS_INLINE static constexpr SlotStart Unchecked(
      uintptr_t tagged_address) {
#if PA_X86_DCHECK_POISON_TOP_BYTE
    if (tagged_address != 0 &&
        tagging::SlotTagSpec::Extract(tagged_address) == 0) {
      tagged_address = static_cast<uintptr_t>(tagging::SlotTagSpec::Attach(
          tagged_address, tagging::kX86DcheckPoisonTag));
    }
#endif
    return SlotStart{tagged_address};
  }
  [[nodiscard]] PA_ALWAYS_INLINE static SlotStart Unchecked(const void* ptr) {
    return Unchecked(reinterpret_cast<uintptr_t>(ptr));
  }

  PA_ALWAYS_INLINE explicit constexpr operator bool() const {
    return tagged_address_ != 0;
  }

  [[nodiscard]] PA_ALWAYS_INLINE constexpr uint8_t ExtractTag() const {
    return tagging::SlotTagSpec::Extract(tagged_address_);
  }

  // Check if this indeed points to the beginning of a slot.
  PA_EXPORT_IF_DCHECK_IS_ON()
  void Check(const PartitionRoot* root) const PA_EMPTY_BODY_IF_DCHECK_IS_OFF();

  [[nodiscard]] PA_ALWAYS_INLINE constexpr UntaggedSlotStart StripTag() const;

  template <typename T = unsigned char>
  [[nodiscard]] PA_ALWAYS_INLINE T* ToObject() const {
#if PA_X86_DCHECK_POISON_TOP_BYTE
    return reinterpret_cast<T*>(
        static_cast<uintptr_t>(tagging::SlotTagSpec::Strip(tagged_address_)));
#else
    return reinterpret_cast<T*>(tagged_address_);
#endif
  }

  // Advances by `n` bytes within a slot of `slot_size` bytes while preserving
  // the pointer tag (no `LDG`).
  template <typename T = void>
  [[nodiscard]] PA_ALWAYS_INLINE T* Offset(size_t n, size_t slot_size) const {
    PA_DCHECK(tagged_address_ != 0 || n == 0);
    PA_DCHECK(n <= slot_size);
    const uintptr_t result = tagged_address_ + n;
    PA_DCHECK(tagging::SlotTagSpec::Extract(result) == ExtractTag());
#if PA_X86_DCHECK_POISON_TOP_BYTE
    return reinterpret_cast<T*>(
        static_cast<uintptr_t>(tagging::SlotTagSpec::Strip(result)));
#else
    return reinterpret_cast<T*>(result);
#endif
  }

  PA_ALWAYS_INLINE constexpr bool operator==(SlotStart other) const {
    return tagged_address_ == other.tagged_address_;
  }
};

static_assert(sizeof(SlotStart) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<SlotStart>);
static_assert(std::is_trivially_destructible_v<SlotStart>);
static_assert(std::is_standard_layout_v<SlotStart>);
static_assert(std::is_aggregate_v<SlotStart>);

// Represents an address of a slot start, MTE-untagged, built on `UntaggedAddr`.
// NOTE: Must remain an aggregate type (see note above internal::SlotSpanStart)
// to be returned in %rax under MSVC x64 ABI without hidden pointer (sret).
class UntaggedSlotStart {
 public:
  tagging::UntaggedAddr addr_ = {};

  // `UntaggedSlotStart::Checked()` may perform runtime checks to confirm that
  // it is indeed a slot start. Prefer this variant for untrusted input or
  // payload which can be corrupted by Use-after-Free etc.
  // `UntaggedSlotStart::Unchecked()` only DCHECKs that the top byte is zero.
  [[nodiscard]] static UntaggedSlotStart Checked(uintptr_t address,
                                                 const PartitionRoot* root) {
    UntaggedSlotStart ret = Unchecked(address);
    ret.Check(root);
    return ret;
  }
  [[nodiscard]] static UntaggedSlotStart Checked(tagging::UntaggedAddr address,
                                                 const PartitionRoot* root) {
    UntaggedSlotStart ret{address};
    ret.Check(root);
    return ret;
  }
  [[nodiscard]] PA_ALWAYS_INLINE static constexpr UntaggedSlotStart Unchecked(
      uintptr_t address) {
    return UntaggedSlotStart{tagging::UntaggedAddr::FromUntaggedValue(address)};
  }
  [[nodiscard]] PA_ALWAYS_INLINE static constexpr UntaggedSlotStart Unchecked(
      tagging::UntaggedAddr address) {
    return UntaggedSlotStart{address};
  }

  PA_ALWAYS_INLINE explicit constexpr operator bool() const {
    return static_cast<bool>(addr_);
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr uintptr_t value() const {
    return addr_.value();
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr tagging::UntaggedAddr
  AsUntaggedAddr() const {
    return addr_;
  }
  [[nodiscard]] PA_ALWAYS_INLINE constexpr ptrdiff_t offset(
      uintptr_t other) const {
    return static_cast<ptrdiff_t>(other - addr_.value());
  }

  // Check if this indeed points to the beginning of a slot.
  PA_EXPORT_IF_DCHECK_IS_ON()
  void Check(const PartitionRoot* root) const PA_EMPTY_BODY_IF_DCHECK_IS_OFF();

  // Attaches a known tag in register bits with a single OR (cheap alternative
  // to `LoadTagFromMemory()`, which executes an `LDG`).
  [[nodiscard]] PA_ALWAYS_INLINE constexpr SlotStart WithTag(
      uint8_t tag) const {
#if PA_X86_DCHECK_POISON_TOP_BYTE
    if (addr_ && tag == 0) {
      tag = tagging::kX86DcheckPoisonTag;
    }
#endif
    return SlotStart{static_cast<uintptr_t>(
        tagging::SlotTagSpec::Attach(addr_.value(), tag))};
  }

  // Converts to a `SlotStart` for a slot whose memory is not MTE-tagged (such
  // as direct-mapped or large normal-bucket slots).
  [[nodiscard]] PA_ALWAYS_INLINE constexpr SlotStart WithoutTag() const {
    return WithTag(0);
  }

  // Loads the allocation tag from MTE tag RAM (`LDG` on MTE hardware).
  [[nodiscard]] PA_ALWAYS_INLINE SlotStart LoadTagFromMemory() const {
    return SlotStart::Unchecked(addr_.LoadTagFromMemory());
  }

  PA_ALWAYS_INLINE constexpr bool operator==(UntaggedSlotStart other) const {
    return addr_ == other.addr_;
  }
  PA_ALWAYS_INLINE constexpr bool operator==(
      tagging::UntaggedAddr other) const {
    return addr_ == other;
  }
  PA_ALWAYS_INLINE constexpr bool operator==(uintptr_t other) const {
    return addr_.value() == other;
  }
};

static_assert(sizeof(UntaggedSlotStart) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<UntaggedSlotStart>);
static_assert(std::is_trivially_destructible_v<UntaggedSlotStart>);
static_assert(std::is_standard_layout_v<UntaggedSlotStart>);
static_assert(std::is_aggregate_v<UntaggedSlotStart>);

namespace internal {

constexpr ptrdiff_t SlotSpanStart::offset(UntaggedSlotStart other) const {
  return offset(other.value());
}

constexpr UntaggedSlotStart SlotSpanStart::AsSlotStart() const {
  return UntaggedSlotStart::Unchecked(address_);
}

constexpr UntaggedSlotStart SlotSpanStart::GetNthSlotStart(
    size_t n,
    size_t slot_size) const {
  return UntaggedSlotStart::Unchecked(address_ + n * slot_size);
}

}  // namespace internal

constexpr UntaggedSlotStart SlotStart::StripTag() const {
  return UntaggedSlotStart::Unchecked(
      static_cast<uintptr_t>(tagging::SlotTagSpec::Strip(tagged_address_)));
}

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_SLOT_START_H_
