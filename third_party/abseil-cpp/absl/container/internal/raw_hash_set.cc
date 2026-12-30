// Copyright 2018 The Abseil Authors.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "absl/container/internal/raw_hash_set.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/base/config.h"
#include "absl/base/dynamic_annotations.h"
#include "absl/base/internal/endian.h"
#include "absl/base/internal/raw_logging.h"
#include "absl/base/optimization.h"
#include "absl/container/internal/container_memory.h"
#include "absl/container/internal/hashtable_control_bytes.h"
#include "absl/container/internal/hashtablez_sampler.h"
#include "absl/functional/function_ref.h"
#include "absl/hash/hash.h"

namespace absl {
ABSL_NAMESPACE_BEGIN
namespace container_internal {

// Represents a control byte corresponding to a full slot with arbitrary hash.
constexpr ctrl_t ZeroCtrlT() { return static_cast<ctrl_t>(0); }

// A single byte for default-constructed iterators. We leave it uninitialized
// because reading this memory is a bug.
ABSL_DLL char kDefaultIterSlot;

// We need one full byte followed by a sentinel byte for iterator::operator++.
ABSL_CONST_INIT ABSL_DLL const ctrl_t kSooControl[2] = {ZeroCtrlT(),
                                                        ctrl_t::kSentinel};
// We need one full byte followed by a sentinel byte for iterator::operator++.
ABSL_CONST_INIT ABSL_DLL const ctrl_t kInsertIteratorControl[2] = {
    ZeroCtrlT(), ctrl_t::kSentinel};

namespace {

#ifdef ABSL_SWISSTABLE_ASSERT
#error ABSL_SWISSTABLE_ASSERT cannot be directly set
#else
// We use this macro for assertions that users may see when the table is in an
// invalid state that sanitizers may help diagnose.
#define ABSL_SWISSTABLE_ASSERT(CONDITION) \
  assert((CONDITION) && "Try enabling sanitizers.")
#endif

void ValidateMaxSize([[maybe_unused]] size_t size,
                     [[maybe_unused]] size_t key_size,
                     [[maybe_unused]] size_t slot_size) {
  ABSL_SWISSTABLE_ASSERT(size <= MaxValidSize(key_size, slot_size));
}
void ValidateMaxCapacity(size_t capacity, [[maybe_unused]] size_t key_size,
                         [[maybe_unused]] size_t slot_size) {
  if (capacity <= 1) return;
  ABSL_SWISSTABLE_ASSERT(capacity <= MaxValidCapacity(key_size, slot_size));
}

// Returns "random" seed.
inline size_t RandomSeed() {
  constexpr size_t kIncrement = 0xad53;
#ifdef ABSL_HAVE_THREAD_LOCAL
  static thread_local size_t counter = 0;
  counter += kIncrement;
  size_t value = counter;
#else   // ABSL_HAVE_THREAD_LOCAL
  static std::atomic<size_t> counter(0);
  size_t value = counter.fetch_add(kIncrement, std::memory_order_relaxed);
#endif  // ABSL_HAVE_THREAD_LOCAL
  // Shift right by 12 so the low bits include page-level ASLR entropy.
  return value ^
         static_cast<size_t>(reinterpret_cast<uintptr_t>(&counter) >> 12);
}

bool ShouldRehashForBugDetection(size_t capacity) {
  // Note: we can't use the abseil-random library because abseil-random
  // depends on swisstable. We want to return true with probability
  // `min(1, RehashProbabilityConstant() / capacity())`. In order to do this,
  // we probe based on a random hash and see if the offset is less than
  // RehashProbabilityConstant().
  return probe(ProbeCapacity(capacity), absl::HashOf(RandomSeed())).offset() <
         RehashProbabilityConstant();
}

// Returns the top bit of H1 (which includes a bit of the per-table seed), used
// by small tables to choose between two positions for a new element.
bool H1TopBit(size_t hash) {
  return (H1(hash) >> (sizeof(size_t) * 8 - 1)) != 0;
}

size_t HashForKey(const CommonFields& common, EncodedHashKey hasher,
                  HashForKeyFn get_hash) {
  return ApplySeed(get_hash(hasher), common.seed());
}

// Returns the offset of the new element after resize from capacity 1 to 3.
size_t Resize1To3NewOffset(size_t hash) {
  // After resize from capacity 1 to 3, we always have exactly the slot with
  // index 1 occupied, so we need to insert either at index 0 or index 2.
  static_assert(SooSlotIndex() == 1);
  return H1TopBit(hash) ? 2 : 0;
}

// Returns the address of the ith slot in slots where each slot occupies
// slot_size.
inline void* SlotAddress(void* slot_array, size_t slot, size_t slot_size) {
  return static_cast<void*>(static_cast<char*>(slot_array) +
                            (slot * slot_size));
}

// Returns the address of the slot `i` iterations after `slot` assuming each
// slot has the specified size.
inline void* NextSlot(void* slot, size_t slot_size, size_t i = 1) {
  return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(slot) +
                                 slot_size * i);
}

// Returns the address of the slot just before `slot` assuming each slot has the
// specified size.
inline void* PrevSlot(void* slot, size_t slot_size) {
  return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(slot) - slot_size);
}

}  // namespace

// Must be defined out-of-line to avoid MSVC error C2482 on some platforms,
// which is caused by non-constexpr initialization.
uint8_t NextHashTableSeed() { return static_cast<uint8_t>(RandomSeed()); }

GenerationType* EmptyGeneration() {
  if (SwisstableGenerationsEnabled()) {
    constexpr size_t kNumEmptyGenerations = 1024;
    static constexpr GenerationType kEmptyGenerations[kNumEmptyGenerations]{};
    return const_cast<GenerationType*>(
        &kEmptyGenerations[RandomSeed() % kNumEmptyGenerations]);
  }
  return nullptr;
}

size_t TestOnlyH2Mask() { return size_t{0x7f}; }

size_t TestOnlyIgnoredBitsMask() {
  // H2 uses the low 7 bits and H1 uses the high bits (via MultiplyHigh). On
  // 64-bit, we ignore bits 7..25 because max table capacity fits in 38 bits
  // (kNumPositionsShift == 26). We use all the hash bits in 32-bit mode so the
  // mask is 0 in that case.
  if constexpr (sizeof(size_t) == 8) {
    return ((size_t{1} << 26) - 1) & ~TestOnlyH2Mask();
  }
  return 0;
}

size_t TestOnlyStuckBits(const HashtablezInfo& info) {
  return (info.hashes_bitwise_and.load(std::memory_order_relaxed) |
          ~info.hashes_bitwise_or.load(std::memory_order_relaxed)) &
         ~TestOnlyIgnoredBitsMask();
}

bool CommonFieldsGenerationInfoEnabled::
    should_rehash_for_bug_detection_on_insert(size_t capacity) const {
  if (reserved_growth_ == kReservedGrowthJustRanOut) return true;
  if (reserved_growth_ > 0) return false;
  return ShouldRehashForBugDetection(capacity);
}

namespace {

// Probes an array of control bits using a probe sequence,
// and returns the mask corresponding to the first group with a deleted or empty
// slot.
inline Group::NonIterableBitMaskType probe_till_first_non_full_group(
    const ctrl_t* ctrl, probe_seq<Group::kWidth>& seq,
    [[maybe_unused]] size_t capacity) {
  while (true) {
    GroupFullEmptyOrDeleted g{ctrl + seq.offset()};
    auto mask = g.MaskEmptyOrDeleted();
    if (mask) {
      return mask;
    }
    seq.next();
  }
}

FindInfo find_first_non_full_from_offset(size_t cap, const ctrl_t* ctrl,
                                         size_t offset) {
  auto seq = probe_from_offset(ProbeCapacity(cap), offset);
  if (IsEmptyOrDeleted(ctrl[seq.offset()])) {
    return {seq.offset(), /*probe_length=*/0};
  }
  auto mask = probe_till_first_non_full_group(ctrl, seq, cap);
  return {seq.offset(mask.LowestBitSet()), seq.index()};
}

// Copies the leading control bytes into the cloned tail past the sentinel,
// clamping the length for single-group tables.
inline void CopyClonedCtrlBytes(size_t capacity, ctrl_t* ctrl) {
  ABSL_SWISSTABLE_ASSERT(!IsSmallCapacity(capacity));
  std::memcpy(ctrl + capacity + 1, ctrl,
              (std::min)(capacity, NumClonedBytes()));
}

// Cold fallback when the first group is full.
ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE size_t
FindTransferSlotCold(ProbeCapacity probe_cap, size_t offset, ctrl_t* ctrl,
                     size_t& total_probe_length) {
  const size_t cap = probe_cap.capacity();
  // A table with a single group always has an empty slot in the first group.
  ABSL_ASSUME(cap >= Group::kWidth);
  CopyClonedCtrlBytes(cap, ctrl);
  auto seq = probe_from_offset(probe_cap, offset);
  seq.next();
  const auto mask = probe_till_first_non_full_group(ctrl, seq, cap);
  total_probe_length += seq.index();
  return seq.offset(mask.LowestBitSet());
}

// Finds an empty slot for transfer starting at the given offset without relying
// on the cloned tail being mirrored.
inline size_t FindTransferSlot(ProbeCapacity probe_cap, size_t offset,
                               ctrl_t* ctrl, size_t& total_probe_length) {
  const auto first = GroupFullEmptyOrDeleted(ctrl + offset).MaskEmpty();
  if (ABSL_PREDICT_TRUE(first)) {
    const size_t dst = offset + first.LowestBitSet();
    if (ABSL_PREDICT_TRUE(dst < probe_cap.capacity())) return dst;
    // The group wraps, and its slots before the end are full.
    const auto wrapped = GroupFullEmptyOrDeleted(ctrl).MaskEmpty();
    if (wrapped) {
      const size_t wrapped_dst = wrapped.LowestBitSet();
      const size_t limit = offset + Group::kWidth - probe_cap.num_positions();
      if (wrapped_dst < limit) return wrapped_dst;
    }
  }
  return FindTransferSlotCold(probe_cap, offset, ctrl, total_probe_length);
}

// Fallback when the single-byte guess is occupied. Finds an empty slot without
// relying on the cloned tail being mirrored and stores the new control byte.
ABSL_ATTRIBUTE_NOINLINE size_t
FindAndSetTransferSlot(ProbeCapacity probe_cap, size_t offset, h2_t h2,
                       ctrl_t* ctrl, size_t& total_probe_length) {
  const size_t dst =
      FindTransferSlot(probe_cap, offset, ctrl, total_probe_length);
  ABSL_SWISSTABLE_ASSERT(dst < probe_cap.capacity());
  ABSL_SWISSTABLE_ASSERT(IsEmpty(ctrl[dst]));
  ctrl[dst] = static_cast<ctrl_t>(h2);
  return dst;
}

// Probes an array of control bits using a probe sequence derived from `hash`,
// and returns the offset corresponding to the first deleted or empty slot.
//
// Behavior when the entire table is full is undefined.
//
// NOTE: this function must work with tables having both empty and deleted
// slots in the same group. Such tables appear during `erase()`.
FindInfo find_first_non_full(size_t cap, const ctrl_t* ctrl, size_t hash) {
  return find_first_non_full_from_offset(
      cap, ctrl, ProbeCapacity(cap).H1ToOffset(H1(hash)));
}

// Same as `find_first_non_full`, but returns the mask corresponding to the
// first group with a deleted or empty slot.
std::pair<FindInfo, Group::NonIterableBitMaskType> find_first_non_full_group(
    const CommonFields& common, size_t hash) {
  auto seq = probe(common, hash);
  auto mask =
      probe_till_first_non_full_group(common.control(), seq, common.capacity());
  return {{seq.offset(), seq.index()}, mask};
}

template <class Fn>
void IterateOverFullSlotsImpl(const ctrl_t* ctrl, void* slot, size_t capacity,
                              size_t slot_size, Fn cb) {
  ABSL_SWISSTABLE_ASSERT(IsValidCapacity(capacity));
  ABSL_SWISSTABLE_ASSERT(!IsSmallCapacity(capacity));
  ABSL_SWISSTABLE_ASSERT(ctrl[capacity] == ctrl_t::kSentinel);
  // Multi-group capacities align the sentinel to a group boundary, so only
  // single-group tables need masking to exclude cloned control bytes.
  const ctrl_t* const ctrl_end = ctrl + capacity + 1;
  auto mask = GroupFullEmptyOrDeleted(ctrl).MaskFull();
  if (capacity < Group::kWidth - 1) {
    mask = mask.MaskFirstN(capacity);
  }
  while (true) {
    for (uint32_t i : mask) {
      ABSL_SWISSTABLE_ASSERT(IsFull(ctrl[i]) &&
                             "hash table was modified unexpectedly");
      cb(ctrl + i, SlotAddress(slot, i, slot_size));
    }
    ctrl += Group::kWidth;
    if (ctrl >= ctrl_end) return;
    slot = NextSlot(slot, slot_size, Group::kWidth);
    mask = GroupFullEmptyOrDeleted(ctrl).MaskFull();
  }
}

template <class Fn>
void IterateOverFullSlotsImpl(const CommonFields& c, size_t slot_size, Fn cb) {
  if (c.empty()) return;
  const size_t cap = c.capacity();
  ABSL_ASSUME(cap > kMaxSmallCapacity);
  // Count visited slots only in debug builds so the optimizer does not emit an
  // unused induction counter in release builds.
  if constexpr (kIsDebug) {
    [[maybe_unused]] const size_t original_size = c.size();
    [[maybe_unused]] size_t visited = 0;
    IterateOverFullSlotsImpl(c.control(), c.slot_array(cap), cap, slot_size,
                             [&](const ctrl_t* ctrl, void* slot) {
                               cb(ctrl, slot);
                               ++visited;
                             });
    // Erasure of the current element is allowed in the callback for
    // absl::erase_if, so the final size may be smaller than the initial size.
    ABSL_SWISSTABLE_ASSERT(visited == original_size &&
                           original_size >= c.size() &&
                           "hash table was modified unexpectedly");
  } else {
    IterateOverFullSlotsImpl(c.control(), c.slot_array(cap), cap, slot_size,
                             cb);
  }
}

}  // namespace

#ifndef NDEBUG
ReentranceGuard::ReentranceGuard(CommonFields& common)
    : common_(common), capacity_(common.maybe_invalid_capacity()) {
  common_.set_capacity(HashtableCapacity::CreateReentrance());
}

ReentranceGuard::~ReentranceGuard() { common_.set_capacity(capacity_); }
#endif  // NDEBUG

void CommonFields::AssertInSooModeImpl() const {
  ABSL_SWISSTABLE_ASSERT(capacity() == SooCapacity());
  ABSL_SWISSTABLE_ASSERT(!has_infoz());
}

void CommonFields::AssertNotDebugCapacityImpl() const {
  const HashtableCapacity cap = maybe_invalid_capacity();
  assert(!cap.IsReentrance() &&
         "Reentrant container access during element construction/destruction "
         "is not allowed.");
  if (cap.IsDestroyed()) {
    ABSL_RAW_LOG(FATAL, "Use of destroyed hash table.");
  }
  if (SwisstableGenerationsEnabled() && ABSL_PREDICT_FALSE(cap.IsMovedFrom())) {
    if (cap.IsSelfMovedFrom()) {
      // If this log triggers, then a hash table was move-assigned to itself
      // and then used again later without being reinitialized.
      ABSL_RAW_LOG(FATAL, "Use of self-move-assigned hash table.");
    }
    ABSL_RAW_LOG(FATAL, "Use of moved-from hash table.");
  }
}

void CommonFields::annotate_for_bug_detection_on_move(
    CommonFields& that, const PolicyFunctions& policy) {
  ABSL_SWISSTABLE_ASSERT(SwisstableGenerationsEnabled());
  that.set_capacity(this == &that ? HashtableCapacity::CreateSelfMovedFrom()
                                  : HashtableCapacity::CreateMovedFrom());
  if (!maybe_invalid_capacity().IsValid() ||
      capacity() == policy.alloc_policy->soo_capacity()) {
    return;
  }
  increment_generation();
  if (!empty() && ShouldRehashForBugDetection(capacity())) {
    ResizeAllocatedTableWithSeedChange(*this, policy, capacity());
  }
}

void ConvertDeletedToEmptyAndFullToDeleted(ctrl_t* ctrl, size_t capacity) {
  ABSL_SWISSTABLE_ASSERT(ctrl[capacity] == ctrl_t::kSentinel);
  ABSL_SWISSTABLE_ASSERT(IsValidCapacity(capacity));
  ABSL_SWISSTABLE_ASSERT(!is_single_group(capacity));
  for (ctrl_t* pos = ctrl; pos < ctrl + capacity; pos += Group::kWidth) {
    Group{pos}.ConvertSpecialToEmptyAndFullToDeleted(pos);
  }
  // Copy the cloned ctrl bytes.
  std::memcpy(ctrl + capacity + 1, ctrl, NumClonedBytes());
  ctrl[capacity] = ctrl_t::kSentinel;
}

void IterateOverFullSlots(const CommonFields& c, size_t slot_size,
                          absl::FunctionRef<void(const ctrl_t*, void*)> cb) {
  IterateOverFullSlotsImpl(c, slot_size, cb);
}

void CommonFields::InitGrowthLeftNoDeleted(size_t growth_left,
                                           size_t capacity) {
  if (capacity <= GrowthInfoLowerBound::kMaxGrowthLeftLowerBound) {
    inline_data_.set_growth_info_lower_bound(
        GrowthInfoLowerBound(static_cast<uint8_t>(growth_left)));
  } else {
    const size_t overflow =
        growth_left > GrowthInfoLowerBound::kMaxGrowthLeftLowerBound
            ? (growth_left >> kGrowthLeftOverflowShift) - 1
            : 0;
    const size_t lower_bound =
        growth_left - (overflow << kGrowthLeftOverflowShift);
    inline_data_.set_growth_info_lower_bound(
        GrowthInfoLowerBound(static_cast<uint8_t>(lower_bound)));
    SetGrowthInfoOverflow(overflow);
  }
}

size_t CommonFields::GetGrowthLeftTotalSlow(size_t capacity) const {
  size_t result = inline_data_.growth_info_lower_bound().GetGrowthLeft();
  if (capacity > GrowthInfoLowerBound::kMaxGrowthLeftLowerBound) {
    result += GetOverflowGrowthLeft() << kGrowthLeftOverflowShift;
  }
  return result;
}

void CommonFields::OverwriteFullAsEmpty() {
  if (inline_data_.growth_info_lower_bound().GetGrowthLeft() <
      GrowthInfoLowerBound::kMaxGrowthLeftLowerBound) {
    inline_data_.overwrite_full_as_empty_in_lower_bound();
  } else {
    // Carry one overflow unit (128) to growth_left_overflow and reset
    // lower_bound from 255 to 128 so subsequent erases stay inline.
    inline_data_.decrement_growth_info_lower_bound(kGrowthLeftOverflowUnit - 1);
    SetGrowthInfoOverflow(GetOverflowGrowthLeft() + 1);
  }
}

GrowthInfoLowerBound CommonFields::RebalanceGrowthLeftLowerBound(
    size_t capacity) {
  auto growth_left_lower_bound = GetGrowthInfoLowerBound();
  if (capacity <= GrowthInfoLowerBound::kMaxGrowthLeftLowerBound ||
      // For tables with deleted slots, we often call rebalance even if
      // we have growth left in the lower bound.
      growth_left_lower_bound.HasDeletedAndGrowthLeft()) {
    return growth_left_lower_bound;
  } else {
    return RebalanceGrowthLeftLowerBoundLargeCapacity();
  }
}

ABSL_ATTRIBUTE_NOINLINE GrowthInfoLowerBound
CommonFields::RebalanceGrowthLeftLowerBoundLargeCapacity() {
  const size_t overflow_growth_left = GetOverflowGrowthLeft();
  const size_t lower_bound_growth_left = GetGrowthLeftLowerBound();
  if (overflow_growth_left > 0 &&
      lower_bound_growth_left <=
          GrowthInfoLowerBound::kMaxGrowthLeftLowerBound -
              kGrowthLeftOverflowUnit) {
    SetGrowthInfoOverflow(overflow_growth_left - 1);
    inline_data_.increment_growth_info_lower_bound(kGrowthLeftOverflowUnit);
  }
  auto result = GetGrowthInfoLowerBound();
  ABSL_SWISSTABLE_ASSERT(
      (result.GetGrowthLeft() > 0 ||
       (GetGrowthLeftLowerBound() == 0 && GetOverflowGrowthLeft() == 0)) &&
      "rebalance may return 0 only if we have absolutely no growth left");
  return result;
}

HashtablezInfoHandle CommonFields::infoz_from_control(ctrl_t* ctrl) const {
  // growth_info is stored before control bytes.
  ABSL_SWISSTABLE_ASSERT(has_infoz());
  HashtablezInfoHandle res;
  void* src = reinterpret_cast<char*>(ctrl) -
              MetadataBeforeControlSize(/*has_infoz=*/true, capacity());
  std::memcpy(&res, src, sizeof(HashtablezInfoHandle));
  return res;
}

HashtablezInfoHandle CommonFields::infoz_ptr() const {
  return infoz_from_control(control());
}

void CommonFields::set_infoz(HashtablezInfoHandle infoz) {
  ABSL_SWISSTABLE_ASSERT(has_infoz());
  void* dst = reinterpret_cast<char*>(control()) -
              MetadataBeforeControlSize(/*has_infoz=*/true, capacity());
  std::memcpy(dst, &infoz, sizeof(HashtablezInfoHandle));
}

// Leading parameters match `operator new(size_t)` and
// `operator delete(void*, size_t)` so callers set up those argument registers
// once before branching on `is_custom_alloc`.
//
// The prototypes below only exist to silence -Wmissing-prototypes.
// We define these functions with external linkage so compiler does not split
// `policy` into scalar arguments at every caller.
void* CustomAllocate(size_t alloc_size, const AllocPolicy& __restrict policy,
                     CommonFields& common);
void CustomDeallocate(void* backing_array, size_t alloc_size,
                      const AllocPolicy& __restrict policy,
                      CommonFields& common);

ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void* CustomAllocate(
    size_t alloc_size, const AllocPolicy& __restrict policy,
    CommonFields& common) {
  ABSL_SWISSTABLE_ASSERT(policy.is_custom_alloc);
  const auto& custom = static_cast<const CustomAllocPolicy&>(policy);
  return custom.alloc(custom.get_char_alloc(common), alloc_size);
}

ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void CustomDeallocate(
    void* backing_array, size_t alloc_size,
    const AllocPolicy& __restrict policy, CommonFields& common) {
  ABSL_SWISSTABLE_ASSERT(policy.is_custom_alloc);
  const auto& custom = static_cast<const CustomAllocPolicy&>(policy);
  custom.dealloc(custom.get_char_alloc(common), backing_array, alloc_size);
}

namespace {

void DeallocBackingArrayImpl(CommonFields& c,
                             const AllocPolicy& __restrict policy,
                             size_t capacity, ctrl_t* ctrl, size_t slot_size,
                             bool has_infoz) {
  RawHashSetLayout layout(capacity, slot_size, policy.slot_align_mask,
                          has_infoz);
  void* backing_array = ctrl - layout.control_offset();
  const size_t alloc_size = layout.alloc_size();
  // Unpoison before returning the memory to the allocator.
  SanitizerUnpoisonMemoryRegion(backing_array, alloc_size);
  if (ABSL_PREDICT_TRUE(!policy.is_custom_alloc)) {
    DeallocateBackingArray<kStandardBackingArrayAlignment,
                           std::allocator<char>>(&c, backing_array, alloc_size);
  } else {
    CustomDeallocate(backing_array, alloc_size, policy, c);
  }
}

void DeallocBackingArrayImpl(CommonFields& c,
                             const AllocPolicy& __restrict policy) {
  DeallocBackingArrayImpl(c, policy, c.capacity(), c.control(),
                          policy.slot_size, c.has_infoz());
}

}  // namespace

void UnregisterAndDeallocBackingArray(CommonFields& c,
                                      const DtorPolicy& __restrict policy,
                                      DeallocBackingArrayFn dealloc,
                                      void* alloc) {
  c.infoz().Unregister();
  // Read `c.capacity()` after `Unregister()` so `inline_data_` does not need
  // to be spilled across the cold `UnsampleSlow` call (it is reloaded afterward
  // for `has_infoz()` anyway).
  RawHashSetLayout layout(c.capacity(), policy.slot_size,
                          policy.slot_align_mask, c.has_infoz());
  void* backing_array = c.control() - layout.control_offset();
  // Unpoison before returning the memory to the allocator.
  SanitizerUnpoisonMemoryRegion(backing_array, layout.alloc_size());
  dealloc(alloc, backing_array, layout.alloc_size());
}

namespace {

void ResetGrowthLeft(size_t capacity, size_t occupied_elements,
                     CommonFields& common) {
  common.InitGrowthLeftNoDeleted(CapacityToGrowth(capacity) - occupied_elements,
                                 capacity);
}

// Finds guaranteed to exists empty slot from the given position.
// NOTE: this function is almost never triggered inside of the
// DropDeletesWithoutResize, so we keep it simple.
// The table is rather sparse, so empty slot will be found very quickly.
size_t FindEmptySlot(size_t start, size_t end, const ctrl_t* ctrl) {
  for (size_t i = start; i < end; ++i) {
    if (IsEmpty(ctrl[i])) {
      return i;
    }
  }
  ABSL_UNREACHABLE();
}

// Finds guaranteed to exist full slot starting from the given position.
// NOTE: this function is only triggered for rehash(0), when we need to
// go back to SOO state, so we keep it simple.
size_t FindFirstFullSlot(size_t start, size_t end, const ctrl_t* ctrl) {
  for (size_t i = start; i < end; ++i) {
    if (IsFull(ctrl[i])) {
      return i;
    }
  }
  ABSL_UNREACHABLE();
}

// Sets sanitizer poisoning for slot corresponding to control byte being set.
inline void DoSanitizeOnSetCtrl(size_t cap, ctrl_t* ctrl, size_t i, ctrl_t h,
                                size_t slot_size) {
  ABSL_ASSUME(cap > kMaxSmallCapacity);
  ABSL_SWISSTABLE_ASSERT(i < cap);
  void* slot_i =
      SlotAddress(ctrl + NumControlBytesForLargeTable(cap), i, slot_size);
  if (IsFull(h)) {
    SanitizerUnpoisonMemoryRegion(slot_i, slot_size);
  } else {
    SanitizerPoisonMemoryRegion(slot_i, slot_size);
  }
}

// Sets `ctrl[i]` to `h`.
//
// Unlike setting it directly, this function will perform bounds checks and
// mirror the value to the cloned tail if necessary.
inline void SetCtrlNoSanitizeImpl(size_t cap, ctrl_t* ctrl, size_t i,
                                  ctrl_t h) {
  ABSL_SWISSTABLE_ASSERT(i < cap);
  // Select the base pointer rather than the index so `ctrl + cap + 1` does not
  // depend on `i`. When inlined, it can reuse `ctrl + cap` from `slot_array`
  // and be hoisted out of loops.
  ctrl_t* cloned_ctrl_base = i < NumClonedBytes() ? ctrl + cap + 1 : ctrl;
  ctrl[i] = h;
  cloned_ctrl_base[i] = h;
}

inline void SetCtrl(size_t cap, ctrl_t* ctrl, size_t i, ctrl_t h,
                    size_t slot_size) {
  ABSL_SWISSTABLE_ASSERT(!IsSmallCapacity(cap));
  DoSanitizeOnSetCtrl(cap, ctrl, i, h, slot_size);
  SetCtrlNoSanitizeImpl(cap, ctrl, i, h);
}

inline void SetCtrl(size_t cap, ctrl_t* ctrl, size_t i, h2_t h,
                    size_t slot_size) {
  SetCtrl(cap, ctrl, i, static_cast<ctrl_t>(h), slot_size);
}

// Like SetCtrl, but in a single group table, we can save some operations when
// setting the cloned control byte.
inline void SetCtrlInSingleGroupTable(size_t cap, ctrl_t* ctrl, size_t i,
                                      ctrl_t h, size_t slot_size) {
  ABSL_SWISSTABLE_ASSERT(!IsSmallCapacity(cap));
  ABSL_SWISSTABLE_ASSERT(is_single_group(cap));
  DoSanitizeOnSetCtrl(cap, ctrl, i, h, slot_size);
  ctrl[i] = h;
  ctrl[i + cap + 1] = h;
}
// Overload for setting to an occupied `h2_t` rather than a special `ctrl_t`.
inline void SetCtrlInSingleGroupTable(size_t cap, ctrl_t* ctrl, size_t i,
                                      h2_t h, size_t slot_size) {
  SetCtrlInSingleGroupTable(cap, ctrl, i, static_cast<ctrl_t>(h), slot_size);
}

inline void TransferN(CommonFields& common,
                      const PolicyFunctions& __restrict policy, void* dst,
                      void* src, size_t count) {
  if (policy.transfer_n == nullptr) {
    std::memcpy(dst, src, policy.slot_size * count);
  } else {
    policy.transfer_n(&common, dst, src, count);
  }
}

void* DropDeletesWithoutResizeAndPrepareInsert(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    size_t new_hash, size_t capacity) {
  ABSL_SWISSTABLE_ASSERT(common.capacity() == capacity);
  ABSL_SWISSTABLE_ASSERT(IsValidCapacity(capacity));
  ABSL_SWISSTABLE_ASSERT(!is_single_group(capacity));
  ABSL_ASSUME(capacity > kMaxSmallCapacity);

  ctrl_t* ctrl = common.control();
  void* slot_array = common.slot_array(capacity);
  // Algorithm:
  // - mark all DELETED slots as EMPTY
  // - mark all FULL slots as DELETED
  // - for each slot marked as DELETED
  //     hash = Hash(element)
  //     target = find_first_non_full(hash)
  //     if target is in the same group
  //       mark slot as FULL
  //     else if target is EMPTY
  //       transfer element to target
  //       mark slot as EMPTY
  //       mark target as FULL
  //     else if target is DELETED
  //       swap current element with target element
  //       mark target as FULL
  //       repeat procedure for current slot with moved from element (target)
  ConvertDeletedToEmptyAndFullToDeleted(ctrl, capacity);
  const void* hash_fn = policy.hash_fn(common);
  auto hasher = policy.hash_slot;
  const size_t slot_size = policy.slot_size;
  const ProbeCapacity probe_capacity(capacity);

  size_t total_probe_length = 0;
  void* slot_ptr = SlotAddress(slot_array, 0, slot_size);

  // The index of an empty slot that can be used as temporary memory for
  // the swap operation.
  constexpr size_t kUnknownId = ~size_t{};
  size_t tmp_space_id = kUnknownId;

  for (size_t i = 0; i != capacity;
       ++i, slot_ptr = NextSlot(slot_ptr, slot_size)) {
    ABSL_SWISSTABLE_ASSERT(slot_ptr == SlotAddress(slot_array, i, slot_size));
    if (IsEmpty(ctrl[i])) {
      tmp_space_id = i;
      continue;
    }
    if (!IsDeleted(ctrl[i])) continue;
    const size_t hash = ApplySeed((*hasher)(hash_fn, slot_ptr), common.seed());
    const size_t probe_offset = probe_capacity.H1ToOffset(H1(hash));
    const FindInfo target =
        find_first_non_full_from_offset(capacity, ctrl, probe_offset);
    const size_t new_i = target.offset;
    total_probe_length += target.probe_length;

    // Keep the element in place if `new_i == i` or both are in the first probe
    // group.
    const h2_t h2 = H2(hash);
    const bool in_first_group =
        probe_capacity.Distance(probe_offset, i) < Group::kWidth;

    if (ABSL_PREDICT_TRUE(new_i == i ||
                          (target.probe_length == 0 && in_first_group))) {
      SetCtrl(capacity, ctrl, i, h2, slot_size);
      continue;
    }

    void* new_slot_ptr = SlotAddress(slot_array, new_i, slot_size);
    if (IsEmpty(ctrl[new_i])) {
      // Transfer element to the empty spot.
      // SetCtrl poisons/unpoisons the slots so we have to call it at the
      // right time.
      SetCtrl(capacity, ctrl, new_i, h2, slot_size);
      TransferN(common, policy, new_slot_ptr, slot_ptr, 1);
      SetCtrl(capacity, ctrl, i, ctrl_t::kEmpty, slot_size);
      // Initialize or change empty space id.
      tmp_space_id = i;
    } else {
      ABSL_SWISSTABLE_ASSERT(IsDeleted(ctrl[new_i]));
      SetCtrl(capacity, ctrl, new_i, h2, slot_size);
      // Until we are done rehashing, DELETED marks previously FULL slots.

      if (tmp_space_id == kUnknownId) {
        tmp_space_id = FindEmptySlot(i + 1, capacity, ctrl);
      }
      void* tmp_space = SlotAddress(slot_array, tmp_space_id, slot_size);
      SanitizerUnpoisonMemoryRegion(tmp_space, slot_size);

      // Swap i and new_i elements.
      TransferN(common, policy, tmp_space, new_slot_ptr, 1);
      TransferN(common, policy, new_slot_ptr, slot_ptr, 1);
      TransferN(common, policy, slot_ptr, tmp_space, 1);

      SanitizerPoisonMemoryRegion(tmp_space, slot_size);

      // repeat the processing of the ith slot
      --i;
      slot_ptr = PrevSlot(slot_ptr, slot_size);
    }
  }
  // Prepare insert for the new element.
  common.increment_size();
  common.maybe_increment_generation_on_insert();
  ResetGrowthLeft(capacity, common.size(), common);
  FindInfo find_info = find_first_non_full(capacity, ctrl, new_hash);
  SetCtrl(capacity, ctrl, find_info.offset, H2(new_hash), slot_size);
  if (ABSL_PREDICT_FALSE(common.has_infoz())) {
    auto infoz = common.infoz();
    infoz.RecordInsertMiss(UnapplySeed(new_hash, common.seed()),
                           find_info.probe_length);
    infoz.RecordRehash(total_probe_length);
  }
  return SlotAddress(slot_array, find_info.offset, slot_size);
}

bool WasNeverFull(size_t capacity, ctrl_t* ctrl, size_t index) {
  if (is_single_group(capacity)) {
    return true;
  }
  const size_t index_before =
      ProbeCapacity(capacity).WrapSub(index, Group::kWidth);
  const auto empty_after = Group(ctrl + index).MaskEmpty();
  const auto empty_before = Group(ctrl + index_before).MaskEmpty();

  // We count how many consecutive non empties we have to the right and to the
  // left of `it`. If the sum is >= kWidth then there is at least one probe
  // window that might have seen a full group.
  return empty_before && empty_after &&
         static_cast<size_t>(empty_after.TrailingZeros()) +
                 empty_before.LeadingZeros() <
             Group::kWidth;
}

// Updates the control bytes to indicate a completely empty table such that all
// control bytes are kEmpty except for the kSentinel byte.
void ResetCtrl(size_t capacity, ctrl_t* ctrl, void* slot_array,
               size_t slot_size) {
  static constexpr size_t kTwoGroupCapacity = 2 * Group::kWidth - 1;
  if (ABSL_PREDICT_TRUE(capacity <= kTwoGroupCapacity)) {
    if (IsSmallCapacity(capacity)) return;
    std::memset(ctrl, static_cast<int8_t>(ctrl_t::kEmpty), Group::kWidth);
    std::memset(ctrl + capacity, static_cast<int8_t>(ctrl_t::kEmpty),
                Group::kWidth);
    if (capacity == kTwoGroupCapacity) {
      std::memset(ctrl + Group::kWidth, static_cast<int8_t>(ctrl_t::kEmpty),
                  Group::kWidth);
    }
  } else {
    std::memset(ctrl, static_cast<int8_t>(ctrl_t::kEmpty),
                capacity + 1 + NumClonedBytes());
  }
  ctrl[capacity] = ctrl_t::kSentinel;
  SanitizerPoisonMemoryRegion(slot_array, slot_size * capacity);
}

// Initializes control bytes for growing from capacity 1 to 3.
// `orig_h2` is placed in the position `SooSlotIndex()`.
// `new_h2` is placed in the position `new_offset`.
ABSL_ATTRIBUTE_ALWAYS_INLINE inline void InitializeThreeElementsControlBytes(
    h2_t orig_h2, h2_t new_h2, size_t new_offset, ctrl_t* new_ctrl) {
  static constexpr size_t kNewCapacity = kInitialAllocatedCapacity;
  static_assert(kNewCapacity == 3);
  static_assert(is_single_group(kNewCapacity));
  static_assert(SooSlotIndex() == 1);
  ABSL_SWISSTABLE_ASSERT(new_offset == 0 || new_offset == 2);

  static constexpr uint64_t kEmptyXorSentinel =
      static_cast<uint8_t>(ctrl_t::kEmpty) ^
      static_cast<uint8_t>(ctrl_t::kSentinel);
  static constexpr uint64_t kEmpty64 = static_cast<uint8_t>(ctrl_t::kEmpty);
  static constexpr size_t kMirroredSooSlotIndex =
      SooSlotIndex() + kNewCapacity + 1;
  // The first 8 bytes, where SOO slot original and mirrored positions are
  // replaced with 0.
  // Result will look like: E0ESE0EE
  static constexpr uint64_t kFirstCtrlBytesWithZeroes =
      k8EmptyBytes ^ (kEmpty64 << (8 * SooSlotIndex())) ^
      (kEmptyXorSentinel << (8 * kNewCapacity)) ^
      (kEmpty64 << (8 * kMirroredSooSlotIndex));

  const uint64_t soo_h2 = static_cast<uint64_t>(orig_h2);
  const uint64_t new_h2_xor_empty =
      static_cast<uint64_t>(new_h2 ^ static_cast<uint8_t>(ctrl_t::kEmpty));
  // Fill the original and mirrored bytes for SOO slot.
  // Result will look like:
  // EHESEHEE
  // Where H = soo_h2, E = kEmpty, S = kSentinel.
  uint64_t first_ctrl_bytes =
      ((soo_h2 << (8 * SooSlotIndex())) | kFirstCtrlBytesWithZeroes) |
      (soo_h2 << (8 * kMirroredSooSlotIndex));
  // Replace original and mirrored empty bytes for the new position.
  // Result for new_offset 0 will look like:
  // NHESNHEE
  // Where H = soo_h2, N = H2(new_hash), E = kEmpty, S = kSentinel.
  // Result for new_offset 2 will look like:
  // EHNSEHNE
  first_ctrl_bytes ^= (new_h2_xor_empty << (8 * new_offset));
  size_t new_mirrored_offset = new_offset + kNewCapacity + 1;
  first_ctrl_bytes ^= (new_h2_xor_empty << (8 * new_mirrored_offset));

  // Fill last bytes with kEmpty.
  std::memset(new_ctrl + kNewCapacity, static_cast<int8_t>(ctrl_t::kEmpty),
              Group::kWidth);
  // Overwrite the first 8 bytes with first_ctrl_bytes.
  absl::little_endian::Store64(new_ctrl, first_ctrl_bytes);

  // Example for group size 16:
  // new_ctrl after 1st memset =      ???EEEEEEEEEEEEEEEE
  // new_offset 0:
  // new_ctrl after 2nd store  =      NHESNHEEEEEEEEEEEEE
  // new_offset 2:
  // new_ctrl after 2nd store  =      EHNSEHNEEEEEEEEEEEE

  // Example for group size 8:
  // new_ctrl after 1st memset =      ???EEEEEEEE
  // new_offset 0:
  // new_ctrl after 2nd store  =      NHESNHEEEEE
  // new_offset 2:
  // new_ctrl after 2nd store  =      EHNSEHNEEEE
}

ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void ReportClearToInfoz(
    CommonFields& c) {
  c.infoz().RecordStorageChanged(0, c.capacity());
}

// Clears the backing array and sets the common fields to the default values for
// empty non-allocated tables. REQUIRES: c.capacity > policy.soo_capacity.
void ClearBackingArrayNoReuse(CommonFields& c,
                              const AllocPolicy& __restrict policy) {
  ABSL_SWISSTABLE_ASSERT(c.capacity() > policy.soo_capacity());
  // We need to record infoz before calling dealloc, which will unregister
  // infoz. Check `IsSampled()` once so `c.infoz()` is not re-evaluated before
  // each cold Hashtablez call.
  if (HashtablezInfoHandle infoz = c.infoz();
      ABSL_PREDICT_FALSE(infoz.IsSampled())) {
    infoz.RecordClearedReservation();
    infoz.RecordStorageChanged(0, policy.soo_capacity());
    infoz.Unregister();
  }
  DeallocBackingArrayImpl(c, policy);
  c = policy.soo_enabled ? CommonFields{soo_tag_t{}}
                         : CommonFields{non_soo_tag_t{}};
}

template <bool kSooEnabled>
void* SingleSlotAddress(CommonFields& c) {
  return kSooEnabled ? c.soo_data() : c.single_non_soo_slot();
}

template <bool kSooEnabled>
void DecrementSmallSize(CommonFields& c) {
  if constexpr (kSooEnabled) {
    c.set_empty_soo();
  } else {
    c.decrement_small_size();
  }
}

}  // namespace

void EraseMetaOnlySmall(CommonFields& c, bool soo_enabled, size_t slot_size) {
  ABSL_SWISSTABLE_ASSERT(c.is_small());
  if (soo_enabled) {
    c.set_empty_soo();
    return;
  }
  c.decrement_small_size();
  c.infoz().RecordErase();
  SanitizerPoisonMemoryRegion(SingleSlotAddress</*kSooEnabled=*/false>(c),
                              slot_size);
}

void EraseMetaOnlyLarge(CommonFields& c, size_t index, size_t slot_size) {
  ABSL_SWISSTABLE_ASSERT(!c.is_small());
  ABSL_SWISSTABLE_ASSERT(IsFull(c.control()[index]) &&
                         "erasing a dangling iterator");
  c.decrement_size();
  c.infoz().RecordErase();

  const size_t cap = c.capacity();
  ctrl_t* ctrl = c.control();
  if (WasNeverFull(cap, ctrl, index)) {
    SetCtrl(cap, ctrl, index, ctrl_t::kEmpty, slot_size);
    c.OverwriteFullAsEmpty();
    return;
  }

  c.OverwriteFullAsDeleted();
  SetCtrl(cap, ctrl, index, ctrl_t::kDeleted, slot_size);
}

void ClearBackingArray(CommonFields& c, const AllocPolicy& __restrict policy,
                       bool reuse) {
  ABSL_SWISSTABLE_ASSERT(c.capacity() > kMaxSmallCapacity);
  if (reuse) {
    c.set_size_to_zero();
    size_t cap = c.capacity();
    ctrl_t* ctrl = c.control();
    void* slot_array = c.slot_array(cap);
    ABSL_SWISSTABLE_ASSERT(cap > policy.soo_capacity());
    ResetCtrl(cap, ctrl, slot_array, policy.slot_size);
    ResetGrowthLeft(cap, /*occupied_elements=*/0, c);
    if (c.has_infoz()) {
      ReportClearToInfoz(c);
    }
  } else {
    ClearBackingArrayNoReuse(c, policy);
  }
}

void DestroySlots(CommonFields& c, size_t slot_size,
                  DestroySlotFn destroy_slot) {
  ABSL_SWISSTABLE_ASSERT(!c.is_small());
  ABSL_SWISSTABLE_ASSERT(destroy_slot != nullptr);
  auto destroy_slot_wrapper = [&](const ctrl_t*, void* slot) {
    destroy_slot(&c, slot);
  };
  if constexpr (SwisstableGenerationsOrDebugEnabled()) {
    CommonFields common_copy(non_soo_tag_t{}, c);
    c.set_capacity(HashtableCapacity::CreateDestroyed());
    IterateOverFullSlotsImpl(common_copy, slot_size, destroy_slot_wrapper);
    c.set_capacity(common_copy.capacity());
  } else {
    IterateOverFullSlotsImpl(c, slot_size, destroy_slot_wrapper);
  }
}

template <bool kSooEnabled>
void Clear(CommonFields& c, const AllocPolicy& __restrict policy,
           DestroySlotFn destroy_slot) {
  if (SwisstableGenerationsEnabled() &&
      c.maybe_invalid_capacity().IsMovedFrom()) {
    c.set_capacity(policy.soo_capacity());
  }
  c.AssertNotDebugCapacity();
  const size_t cap = c.capacity();
  if constexpr (kSooEnabled) {
    ABSL_ASSUME(cap > 0);
  }
  if (c.is_small()) {
    // In the small case, we keep the backing array allocation because the
    // memory overhead is small compared to the potential benefits of reuse.
    if (!c.empty_when_small()) {
      if (destroy_slot != nullptr) {
        destroy_slot(&c, SingleSlotAddress<kSooEnabled>(c));
      }
      DecrementSmallSize<kSooEnabled>(c);
      if constexpr (!kSooEnabled) {
        c.increment_generation();
        SanitizerPoisonMemoryRegion(SingleSlotAddress</*kSooEnabled=*/false>(c),
                                    policy.slot_size);
      }
      c.infoz().RecordStorageChanged(0, cap);
    }
  } else {
    if (destroy_slot != nullptr) {
      DestroySlots(c, policy.slot_size, destroy_slot);
    }
    // Iterating over this container is O(bucket_count()). When bucket_count()
    // is much greater than size(), iteration becomes prohibitively expensive.
    ClearBackingArrayNoReuse(c, policy);
  }
  c.set_reserved_growth(0);
  c.set_reservation_size(0);
}

template <bool kSooEnabled>
void Destruct(CommonFields& c, const DtorPolicy& __restrict policy,
              DeallocBackingArrayFn dealloc, void* alloc) {
  if constexpr (kSooEnabled) {
    ABSL_SWISSTABLE_ASSERT(!c.is_small() || !c.empty());
    if (c.is_small()) {
      ABSL_SWISSTABLE_ASSERT(policy.destroy_slot != nullptr);
      policy.destroy_slot(&c, c.soo_data());
      return;
    }
  } else {
    ABSL_SWISSTABLE_ASSERT(c.capacity() > 0);
  }
  if (policy.destroy_slot != nullptr) {
    if (!kSooEnabled && c.is_small()) {
      if (!c.empty_when_small()) {
        static_assert(kMaxSmallCapacity == 1);
        policy.destroy_slot(&c, c.single_non_soo_slot());
      }
    } else {
      DestroySlots(c, policy.slot_size, policy.destroy_slot);
    }
  }
  UnregisterAndDeallocBackingArray(c, policy, dealloc, alloc);
}
template <bool kSooEnabled>
void Destruct(CommonFields& c, const DtorPolicy& __restrict policy,
              DeallocBackingArrayFn dealloc) {
  Destruct<kSooEnabled>(c, policy, dealloc, /*alloc=*/&c);
}
template <bool kSooEnabled>
void Destruct(CommonFields& c, const DtorPolicy& __restrict policy) {
  Destruct<kSooEnabled>(c, policy, kStandardDeallocBackingArrayFn);
}

void AssertHashEqConsistentImpl(CommonFields& common, const void* hash_fn,
                                HashSlotFn hash_slot, size_t slot_size,
                                bool soo_enabled, size_t hash, const void* key,
                                EqualToKeyFn equal) {
  const PerTableSeed seed = common.seed();

  const auto assert_consistent = [&](const ctrl_t*, void* slot) {
    const bool is_key_equal = equal(&common, key, slot);
    if (!is_key_equal) return;

    [[maybe_unused]] const bool is_hash_equal =
        hash == ApplySeed(hash_slot(hash_fn, slot), seed);
    assert((!is_key_equal || is_hash_equal) &&
           "eq(k1, k2) must imply that hash(k1) == hash(k2). "
           "hash/eq functors are inconsistent.");
  };

  if (common.is_small()) {
    assert_consistent(
        /*unused*/ nullptr,
        soo_enabled ? SingleSlotAddress</*kSooEnabled=*/true>(common)
                    : SingleSlotAddress</*kSooEnabled=*/false>(common));
    return;
  }
  // We only do validation for small tables so that it's constant time.
  if (common.capacity() > 16) return;
  IterateOverFullSlots(common, slot_size, assert_consistent);
}

namespace {

// Sliding one-sided bitmask of recently filled destination slots. A clear bit
// means the slot is definitely full. A set bit means unknown, so forgetting
// slots on a slide is always safe.
class FilledSlotsWindow {
 public:
  // Checks one candidate slot in the first group starting at the given offset,
  // sliding the window if needed. When the candidate is empty, marks it full,
  // writes its index to the output parameter, and returns true.
  ABSL_ATTRIBUTE_ALWAYS_INLINE bool TryClaimFirstEmpty(const ctrl_t* ctrl,
                                                       size_t offset,
                                                       size_t& dst_offset) {
    size_t relative_offset = offset - base_;
    if (ABSL_PREDICT_FALSE(relative_offset > kMaxRelativeOffset)) {
      // Leave room behind the offset for elements arriving out of order.
      const size_t shift = relative_offset - kLookback;
      // If the offset moved behind or too far ahead of the window, reset the
      // mask so all slots are treated as potentially empty.
      maybe_empty_mask_ =
          shift < kBits ? ~(~maybe_empty_mask_ >> shift) : ~size_t{0};
      base_ += shift;
      relative_offset = kLookback;
    }
    // The forced bit keeps the guess in the first group. If the whole group is
    // known to be full, the guess is a full slot and is rejected below.
    const size_t index_in_group =
        TrailingZeros((maybe_empty_mask_ >> relative_offset) | kLastGroupBit);
    // The sentinel byte at capacity is never marked full, so its bit remains
    // set in the mask and stops the scan at or before capacity, where the
    // emptiness check rejects it. Never clearing bits on the non-empty path
    // preserves this invariant so the candidate cannot step into the cloned
    // tail.
    dst_offset = offset + index_in_group;
    if (ABSL_PREDICT_TRUE(IsEmpty(ctrl[dst_offset]))) {
      MarkBitFull(relative_offset + index_in_group);
      return true;
    }
    return false;
  }

  // Marks a slot as full if it lies inside the current window.
  ABSL_ATTRIBUTE_ALWAYS_INLINE void MarkFullIfInWindow(size_t offset) {
    const size_t relative_offset = offset - base_;
    if (relative_offset < kBits) {
      MarkBitFull(relative_offset);
    }
  }

 private:
  static constexpr size_t kBits = sizeof(size_t) * 8;
  static_assert(kBits >= 2 * Group::kWidth);
  // Largest offset relative to the window base that leaves room for a full
  // group inside the mask without sliding. Because subtraction is unsigned,
  // offsets before the window base wrap around and also exceed this bound.
  static constexpr size_t kMaxRelativeOffset = kBits - Group::kWidth;
  static constexpr size_t kLookback = kMaxRelativeOffset / 2;
  static constexpr size_t kLastGroupBit = size_t{1} << (Group::kWidth - 1);

  ABSL_ATTRIBUTE_ALWAYS_INLINE void MarkBitFull(size_t bit) {
    ABSL_SWISSTABLE_ASSERT(bit < kBits);
    maybe_empty_mask_ &= ~(size_t{1} << bit);
  }

  // Destination slot index corresponding to bit 0 of the window mask.
  size_t base_ = 0;
  // Bitmask over slots starting at the window base, where 0 means definitely
  // full and 1 means unknown. Storing 1 for potentially empty slots avoids a
  // bitwise NOT before scanning for the lowest set bit, giving a faster hot
  // path than the inverted representation.
  size_t maybe_empty_mask_ = ~size_t{0};
};

// Hot transfer loop for large-to-large resize and rehash, specialized for
// common relocatable slot sizes.
//
// Loading a whole group that overlaps just-written control bytes stalls on
// store forwarding. FilledSlotsWindow bitmask remembers nearby slots that were
// already filled, so usually a single-byte load is enough to confirm the first
// empty slot.
template <size_t kFixedSlotSize, bool kRelocatable>
ABSL_ATTRIBUTE_NOINLINE size_t FindNewPositionsAndTransferSlotsLarge(
    CommonFields& __restrict common, const PolicyFunctions& __restrict policy,
    const ctrl_t* __restrict old_ctrl, void* __restrict old_slots,
    size_t old_capacity, ctrl_t* __restrict new_ctrl) {
  const size_t new_capacity = common.capacity();
  ABSL_SWISSTABLE_ASSERT(!IsSmallCapacity(new_capacity) &&
                         !IsSmallCapacity(old_capacity));
  ABSL_SWISSTABLE_ASSERT(kRelocatable == (policy.transfer_n == nullptr));

  const void* const hash_fn = policy.hash_fn(common);
  const HashSlotFn hash_slot = policy.hash_slot;
  const PerTableSeed seed = common.seed();
  const size_t slot_size =
      kFixedSlotSize != 0 ? kFixedSlotSize : policy.slot_size;
  [[maybe_unused]] const TransferNFn transfer_n = policy.transfer_n;
  const ProbeCapacity new_probe_cap(new_capacity);
  void* const new_slots = new_ctrl + NumControlBytesForLargeTable(new_capacity);

  FilledSlotsWindow filled;
  size_t total_probe_length = 0;
  IterateOverFullSlotsImpl(
      old_ctrl, old_slots, old_capacity, slot_size,
      [&](const ctrl_t*, void* src_slot) {
        const size_t hash = ApplySeed(hash_slot(hash_fn, src_slot), seed);
        const size_t offset = new_probe_cap.H1ToOffset(H1(hash));
        const h2_t h2 = H2(hash);
        size_t dst_offset;
        if (ABSL_PREDICT_TRUE(
                filled.TryClaimFirstEmpty(new_ctrl, offset, dst_offset))) {
          ABSL_SWISSTABLE_ASSERT(dst_offset < new_capacity);
          new_ctrl[dst_offset] = static_cast<ctrl_t>(h2);
        } else {
          dst_offset = FindAndSetTransferSlot(new_probe_cap, offset, h2,
                                              new_ctrl, total_probe_length);
          filled.MarkFullIfInWindow(dst_offset);
        }
        void* const dst_slot = SlotAddress(new_slots, dst_offset, slot_size);
        SanitizerUnpoisonMemoryRegion(dst_slot, slot_size);
        if constexpr (kRelocatable) {
          std::memcpy(dst_slot, src_slot, slot_size);
        } else {
          transfer_n(&common, dst_slot, src_slot, 1);
        }
      });
  CopyClonedCtrlBytes(new_capacity, new_ctrl);
  return total_probe_length;
}

// Dispatches large-to-large transfer to the appropriate slot-size
// specialization. Returns the total probe length.
size_t FindNewPositionsAndTransferSlotsLargeDispatch(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    const ctrl_t* old_ctrl, void* old_slots, size_t old_capacity,
    ctrl_t* new_ctrl) {
  if (policy.transfer_n != nullptr) {
    return FindNewPositionsAndTransferSlotsLarge<0, false>(
        common, policy, old_ctrl, old_slots, old_capacity, new_ctrl);
  }
  switch (policy.slot_size) {
    case 4:
      return FindNewPositionsAndTransferSlotsLarge<4, true>(
          common, policy, old_ctrl, old_slots, old_capacity, new_ctrl);
    case 8:
      return FindNewPositionsAndTransferSlotsLarge<8, true>(
          common, policy, old_ctrl, old_slots, old_capacity, new_ctrl);
    case 16:
      return FindNewPositionsAndTransferSlotsLarge<16, true>(
          common, policy, old_ctrl, old_slots, old_capacity, new_ctrl);
    case 24:
      return FindNewPositionsAndTransferSlotsLarge<24, true>(
          common, policy, old_ctrl, old_slots, old_capacity, new_ctrl);
    case 32:
      return FindNewPositionsAndTransferSlotsLarge<32, true>(
          common, policy, old_ctrl, old_slots, old_capacity, new_ctrl);
    default:
      return FindNewPositionsAndTransferSlotsLarge<0, true>(
          common, policy, old_ctrl, old_slots, old_capacity, new_ctrl);
  }
}

// Iterates over full slots in the old table, finds new positions for them and
// transfers the slots to the new backing array (`new_ctrl`, `new_slots`).
// `common` must already have the new capacity and the new seed. `new_ctrl` and
// `new_slots` are passed explicitly rather than read from `common` so that the
// old slot may still be stored inline in `common` (full SOO table).
// Returns the total probe length.
size_t FindNewPositionsAndTransferSlots(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    const ctrl_t* old_ctrl, void* old_slots, size_t old_capacity,
    size_t old_size, ctrl_t* new_ctrl, void* new_slots) {
  if (ABSL_PREDICT_FALSE(old_size == 0)) return 0;
  const size_t new_capacity = common.capacity();
  if (ABSL_PREDICT_FALSE(IsSmallCapacity(new_capacity))) {
    ABSL_SWISSTABLE_ASSERT(old_size == 1);
    void* src = IsSmallCapacity(old_capacity)
                    ? old_slots
                    : SlotAddress(old_slots,
                                  FindFirstFullSlot(0, old_capacity, old_ctrl),
                                  policy.slot_size);
    TransferN(common, policy, new_slots, src, 1);
    return 0;
  }
  if (ABSL_PREDICT_FALSE(IsSmallCapacity(old_capacity))) {
    ABSL_SWISSTABLE_ASSERT(old_size == 1);
    const size_t hash = ApplySeed(
        policy.hash_slot(policy.hash_fn(common), old_slots), common.seed());
    size_t offset = ProbeCapacity(new_capacity).H1ToOffset(H1(hash));
    if (ABSL_PREDICT_FALSE(offset == new_capacity)) offset = 0;
    ABSL_SWISSTABLE_ASSERT(IsEmpty(new_ctrl[offset]));
    const size_t slot_size = policy.slot_size;
    SetCtrl(new_capacity, new_ctrl, offset, H2(hash), slot_size);
    TransferN(common, policy, SlotAddress(new_slots, offset, slot_size),
              old_slots, 1);
    return 0;
  }
  return FindNewPositionsAndTransferSlotsLargeDispatch(
      common, policy, old_ctrl, old_slots, old_capacity, new_ctrl);
}

ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void ReportGrowthToInfozImpl(
    CommonFields& common, HashtablezInfoHandle infoz, size_t unseeded_hash,
    size_t total_probe_length, size_t distance_from_desired) {
  infoz.RecordStorageChanged(common.size() - 1, common.capacity());
  infoz.RecordRehash(total_probe_length);
  infoz.RecordInsertMiss(unseeded_hash, distance_from_desired);
  common.set_has_infoz();
  common.set_infoz(infoz);
}

// Specialization to avoid passing two 0s from hot function.
ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void
ReportSingleGroupTableGrowthToInfoz(CommonFields& common, ctrl_t* old_ctrl,
                                    size_t hash) {
  ReportGrowthToInfozImpl(common, common.infoz_from_control(old_ctrl),
                          UnapplySeed(hash, common.seed()),
                          /*total_probe_length=*/0,
                          /*distance_from_desired=*/0);
}

// Specialization that computes the unseeded hash for a single-element table.
ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void
ReportSingleElementTableGrowthToInfozAndForceSample(
    CommonFields& common, const AllocPolicy& __restrict policy,
    EncodedHashKey hasher, HashForKeyFn get_hash) {
  HashtablezInfoHandle infoz = ForcedTrySample(policy);
  ReportGrowthToInfozImpl(common, infoz, get_hash(hasher),
                          /*total_probe_length=*/0,
                          /*distance_from_desired=*/0);
}

// Outlines cold infoz recording so callers do not inline infoz extraction
// or spill registers across SetCtrl. `common` is first and `hash` is third to
// match argument order in callers.
ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void ReportInsertMissToInfoz(
    CommonFields& common, size_t probe_length, size_t hash) {
  common.infoz().RecordInsertMiss(UnapplySeed(hash, common.seed()),
                                  probe_length);
}

// Outlines cold infoz recording with computation of hash so callers can
// avoid calling the hash function in the hot path.
// `common` is first and `hasher` is third to match argument order in callers.
ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void
ReportInsertMissToInfozAndComputeHash(CommonFields& common, size_t probe_length,
                                      EncodedHashKey hasher,
                                      HashForKeyFn get_hash) {
  common.infoz().RecordInsertMiss(get_hash(hasher), probe_length);
}

// Outlines cold infoz recording with computation of probe_length and slot
// address so callers can skip tracking probe_length and tail-call without
// keeping the slot address live across a call (which would cost a callee-saved
// register and a stack frame on every insert).
// (Returning a value passed in by the caller doesn't work: the compiler infers
// that and keeps the caller's copy alive across the call instead.)
ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void*
ReportInsertMissToInfozAndGetSlot(CommonFields& common, size_t slot_size,
                                  size_t hash, size_t target) {
  const ProbeCapacity probe_capacity(common.capacity_impl());
  const size_t cap = probe_capacity.capacity();
  auto seq = probe(probe_capacity, hash);
  while (probe_capacity.Distance(seq.offset(), target) >= Group::kWidth) {
    seq.next();
  }
  common.infoz().RecordInsertMiss(UnapplySeed(hash, common.seed()),
                                  seq.index());
  return SlotAddress(common.slot_array(cap), target, slot_size);
}

ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void ReportGrowthToInfoz(
    CommonFields& common, ctrl_t* old_ctrl, size_t hash,
    size_t total_probe_length, size_t distance_from_desired) {
  ReportGrowthToInfozImpl(common, common.infoz_from_control(old_ctrl),
                          UnapplySeed(hash, common.seed()), total_probe_length,
                          distance_from_desired);
}

ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void ReportResizeToInfoz(
    CommonFields& common, HashtablezInfoHandle infoz,
    size_t total_probe_length) {
  infoz.RecordStorageChanged(common.size(), common.capacity());
  infoz.RecordRehash(total_probe_length);
  common.set_has_infoz();
  common.set_infoz(infoz);
}

ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void
ReportResizeToInfozAndForceSample(CommonFields& common,
                                  const AllocPolicy& __restrict policy) {
  ReportResizeToInfoz(common, ForcedTrySample(policy),
                      /*total_probe_length=*/0);
}

ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void ReportReserveToInfoz(
    CommonFields& common, size_t new_size) {
  common.infoz().RecordReservation(new_size);
}

ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void ReportCompactionToInfoz(
    CommonFields& common, const AllocPolicy& __restrict policy,
    size_t old_capacity, size_t new_capacity) {
  ABSL_SWISSTABLE_ASSERT(common.has_infoz());
  ABSL_SWISSTABLE_ASSERT(old_capacity > 0);
  if (old_capacity <= new_capacity) return;
  HashtablezInfoHandle infoz = common.infoz_ptr();
  if (!infoz.IsSampled()) return;
  auto bytes = [&](size_t cap) {
    return RawHashSetLayout(cap, policy.slot_size, policy.slot_align_mask,
                            /*has_infoz=*/true)
        .alloc_size();
  };
  const size_t old_bytes = bytes(old_capacity);
  const size_t new_bytes = new_capacity == 0 ? 0 : bytes(new_capacity);
  ABSL_SWISSTABLE_ASSERT(old_bytes > new_bytes);
  infoz.RecordCompaction(old_bytes - new_bytes);
}

struct BackingArrayPtrs {
  ctrl_t* ctrl;
  void* slots;
};

BackingArrayPtrs InitBackingArrayPtrs(CommonFields& common, char* mem,
                                      const RawHashSetLayout& layout) {
  const GenerationType old_generation = common.generation();
  common.set_generation_ptr(
      reinterpret_cast<GenerationType*>(mem + layout.generation_offset()));
  common.set_generation(NextGeneration(old_generation));

  return {reinterpret_cast<ctrl_t*>(mem + layout.control_offset()),
          mem + layout.slot_offset()};
}

BackingArrayPtrs AllocBackingArray(CommonFields& common,
                                   const AllocPolicy& __restrict policy,
                                   const RawHashSetLayout& layout) {
  // Perform a direct call in the common case to allow for profile-guided
  // heap optimization (PGHO) to understand which allocation function is used.
  char* mem = static_cast<char*>(
      ABSL_PREDICT_TRUE(!policy.is_custom_alloc)
          ? AllocateBackingArray<kStandardBackingArrayAlignment,
                                 std::allocator<char>>(&common,
                                                       layout.alloc_size())
          : CustomAllocate(layout.alloc_size(), policy, common));
  return InitBackingArrayPtrs(common, mem, layout);
}

BackingArrayPtrs AllocBackingArray(CommonFields& common,
                                   const AllocPolicy& __restrict policy,
                                   size_t& new_capacity, size_t slot_size,
                                   bool has_infoz) {
  return AllocBackingArray(common, policy,
                           RawHashSetLayout(new_capacity, slot_size,
                                            policy.slot_align_mask, has_infoz));
}

void ResizeEmptyNonAllocatedTableImpl(CommonFields& common,
                                      const AllocPolicy& __restrict policy,
                                      size_t new_capacity, bool force_infoz) {
  ABSL_SWISSTABLE_ASSERT(IsValidCapacity(new_capacity));
  ABSL_SWISSTABLE_ASSERT(new_capacity > policy.soo_capacity());
  ABSL_SWISSTABLE_ASSERT(!force_infoz || policy.soo_enabled);
  ABSL_SWISSTABLE_ASSERT(common.capacity() == policy.soo_capacity());
  ABSL_SWISSTABLE_ASSERT(common.empty());
  const size_t slot_size = policy.slot_size;
  const bool has_infoz =
      policy.is_hashtablez_enabled && (force_infoz || ShouldSampleNextTable());

  const auto [new_ctrl, new_slots] =
      AllocBackingArray(common, policy, new_capacity, slot_size, has_infoz);
  common.set_capacity(new_capacity);
  common.set_control(new_ctrl);
  common.set_size_to_zero();
  common.generate_new_seed();

  ResetCtrl(new_capacity, new_ctrl, new_slots, slot_size);
  ResetGrowthLeft(new_capacity, /*occupied_elements=*/0, common);

  if (ABSL_PREDICT_FALSE(has_infoz)) {
    ReportResizeToInfozAndForceSample(common, policy);
  }
}

void AssertSoo([[maybe_unused]] CommonFields& common,
               [[maybe_unused]] const AllocPolicy& __restrict policy) {
  ABSL_SWISSTABLE_ASSERT(policy.soo_enabled);
  ABSL_SWISSTABLE_ASSERT(common.capacity() == policy.soo_capacity());
}
void AssertFullSoo([[maybe_unused]] CommonFields& common,
                   [[maybe_unused]] const AllocPolicy& __restrict policy) {
  AssertSoo(common, policy);
  ABSL_SWISSTABLE_ASSERT(common.size() == policy.soo_capacity());
}

// Kept as a separate function (rather than inlined into its single caller
// `ResizeTableWithSeedChangeImpl`) so that `was_soo` and `common.capacity()`
// are only evaluated for the assertions: `ResizeTableWithSeedChangeImpl` reads
// them later, after a possible early return, and computing them up front would
// keep the values live (in registers or spilled) across that path.
void AssertResizeTableWithSeedChangePreconditions(
    [[maybe_unused]] CommonFields& common,
    [[maybe_unused]] const AllocPolicy& __restrict policy,
    [[maybe_unused]] size_t new_capacity,
    [[maybe_unused]] bool force_sample_soo) {
  ABSL_SWISSTABLE_ASSERT(IsValidCapacity(new_capacity));
  ABSL_SWISSTABLE_ASSERT(new_capacity > policy.soo_capacity());
  [[maybe_unused]] const bool was_soo =
      common.capacity() == policy.soo_capacity();
  ABSL_SWISSTABLE_ASSERT(!was_soo || common.size() == policy.soo_capacity());
  ABSL_SWISSTABLE_ASSERT(!force_sample_soo || was_soo);
}

// Resizes an allocated table or a full SOO table to `new_capacity`, changes the
// table seed and transfers all elements to the new backing array.
// Allocated tables keep their infoz. If `force_sample_soo`, the table must be a
// full SOO table and it is forced to be sampled. If the table was still not
// sampled, it is not resized.
// It is rare to resize a table that is not empty or to resize an SOO table to
// a large size, so this function is shared by all such cases and is kept out of
// line.
// Requires:
//   1. `new_capacity > policy.soo_capacity()`.
//   2. `common.capacity() > policy.soo_capacity()` OR `!common.empty()`.
ABSL_ATTRIBUTE_NOINLINE void ResizeTableWithSeedChangeImpl(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    size_t new_capacity, bool force_sample_soo) {
  const AllocPolicy& alloc_policy = *policy.alloc_policy;
  AssertResizeTableWithSeedChangePreconditions(common, alloc_policy,
                                               new_capacity, force_sample_soo);
  // Note: `has_infoz` determines the layout of the backing array and may be
  // set even if `infoz` is not sampled (see
  // `ReportResizeToInfozAndForceSample`).
  HashtablezInfoHandle infoz;
  bool has_infoz;
  if (force_sample_soo) {
    infoz = ForcedTrySample(alloc_policy);
    // If the table was not sampled (including when hashtablez is disabled for
    // this table), do not resize.
    if (!infoz.IsSampled()) return;
    has_infoz = true;
  } else {
    has_infoz = common.has_infoz();
    infoz = common.infoz();
  }
  const size_t old_capacity = common.capacity();
  const size_t old_size = common.size();
  const bool was_soo = old_capacity == alloc_policy.soo_capacity();
  // `old_ctrl` is not used for SOO tables.
  ctrl_t* const old_ctrl = was_soo ? nullptr : common.control();
  void* const old_slots = was_soo ? common.soo_data()
                                  : (IsSmallCapacity(old_capacity)
                                         ? common.single_non_soo_slot()
                                         : common.slot_array(old_capacity));
  const size_t slot_size = policy.slot_size;

  const auto [new_ctrl, new_slots] = AllocBackingArray(
      common, alloc_policy, new_capacity, slot_size, has_infoz);
  common.set_capacity(new_capacity);
  common.generate_new_seed();
  ResetCtrl(new_capacity, new_ctrl, new_slots, slot_size);
  const size_t total_probe_length = FindNewPositionsAndTransferSlots(
      common, policy, old_ctrl, old_slots, old_capacity, old_size, new_ctrl,
      new_slots);
  // Control is set in `common` only after the transfer to avoid overriding
  // the SOO data.
  common.set_control(new_ctrl);
  common.set_size(old_size);
  // `old_ctrl` is `nullptr` iff `was_soo`. Checking `old_ctrl != nullptr`
  // instead of `!was_soo` avoids keeping `was_soo` (or `soo_capacity`) live
  // across the calls above, since `old_ctrl` is already kept live for
  // `DeallocBackingArrayImpl`.
  if (old_ctrl != nullptr) {
    DeallocBackingArrayImpl(common, alloc_policy, old_capacity, old_ctrl,
                            slot_size, has_infoz);
  }
  ResetGrowthLeft(new_capacity, old_size, common);
  if (ABSL_PREDICT_FALSE(has_infoz)) {
    ReportResizeToInfoz(common, infoz, total_probe_length);
  }
}

void GrowIntoSingleGroupShuffleControlBytes(ctrl_t* __restrict old_ctrl,
                                            size_t old_capacity,
                                            ctrl_t* __restrict new_ctrl,
                                            size_t new_capacity) {
  ABSL_SWISSTABLE_ASSERT(is_single_group(new_capacity));
  constexpr size_t kHalfWidth = Group::kWidth / 2;
  ABSL_ASSUME(old_capacity < kHalfWidth);
  ABSL_ASSUME(old_capacity > 0);
  static_assert(Group::kWidth == 8 || Group::kWidth == 16,
                "Group size is not supported.");

  // NOTE: operations are done with compile time known size = 8.
  // Compiler optimizes that into single ASM operation.

  // Load the bytes from old_capacity. This contains
  // - the sentinel byte
  // - all the old control bytes
  // - the rest is filled with kEmpty bytes
  // Example:
  // old_ctrl =     012S012EEEEEEEEE...
  // copied_bytes = S012EEEE
  uint64_t copied_bytes = absl::little_endian::Load64(old_ctrl + old_capacity);

  // We change the sentinel byte to kEmpty before storing to both the start of
  // the new_ctrl, and past the end of the new_ctrl later for the new cloned
  // bytes. Note that this is faster than setting the sentinel byte to kEmpty
  // after the copy directly in new_ctrl because we are limited on store
  // bandwidth.
  static constexpr uint64_t kEmptyXorSentinel =
      static_cast<uint8_t>(ctrl_t::kEmpty) ^
      static_cast<uint8_t>(ctrl_t::kSentinel);

  // Replace the first byte kSentinel with kEmpty.
  // Resulting bytes will be shifted by one byte old control blocks.
  // Example:
  // old_ctrl = 012S012EEEEEEEEE...
  // before =   S012EEEE
  // after  =   E012EEEE
  copied_bytes ^= kEmptyXorSentinel;

  if (Group::kWidth == 8) {
    // With group size 8, we can grow with two write operations.
    absl::little_endian::Store64(new_ctrl, copied_bytes);

    static constexpr uint64_t kSentinal64 =
        static_cast<uint8_t>(ctrl_t::kSentinel);

    // Prepend kSentinel byte to the beginning of copied_bytes.
    // We have maximum 3 non-empty bytes at the beginning of copied_bytes for
    // group size 8.
    // Example:
    // old_ctrl = 012S012EEEE
    // before =   E012EEEE
    // after  =   SE012EEE
    copied_bytes = (copied_bytes << 8) ^ kSentinal64;
    absl::little_endian::Store64(new_ctrl + new_capacity, copied_bytes);
    // Example for capacity 3:
    // old_ctrl = 012S012EEEE
    // After the first store:
    //           >!
    // new_ctrl = E012EEEE???????
    // After the second store:
    //                  >!
    // new_ctrl = E012EEESE012EEE
    return;
  }

  ABSL_SWISSTABLE_ASSERT(Group::kWidth == 16);  // NOLINT(misc-static-assert)

  // Fill the second half of the main control bytes with kEmpty.
  // For small capacity that may write into mirrored control bytes.
  // It is fine as we will overwrite all the bytes later.
  std::memset(new_ctrl + kHalfWidth, static_cast<int8_t>(ctrl_t::kEmpty),
              kHalfWidth);
  // Fill the second half of the mirrored control bytes with kEmpty.
  std::memset(new_ctrl + new_capacity + kHalfWidth,
              static_cast<int8_t>(ctrl_t::kEmpty), kHalfWidth);
  // Copy the first half of the non-mirrored control bytes.
  absl::little_endian::Store64(new_ctrl, copied_bytes);
  new_ctrl[new_capacity] = ctrl_t::kSentinel;
  // Copy the first half of the mirrored control bytes.
  absl::little_endian::Store64(new_ctrl + new_capacity + 1, copied_bytes);

  // Example for growth capacity 1->3:
  // old_ctrl =                  0S0EEEEEEEEEEEEEE
  // new_ctrl at the end =       E0ESE0EEEEEEEEEEEEE
  //                                    >!
  // new_ctrl after 1st memset = ????????EEEEEEEE???
  //                                       >!
  // new_ctrl after 2nd memset = ????????EEEEEEEEEEE
  //                            >!
  // new_ctrl after 1st store =  E0EEEEEEEEEEEEEEEEE
  // new_ctrl after kSentinel =  E0ESEEEEEEEEEEEEEEE
  //                                >!
  // new_ctrl after 2nd store =  E0ESE0EEEEEEEEEEEEE

  // Example for growth capacity 3->7:
  // old_ctrl =                  012S012EEEEEEEEEEEE
  // new_ctrl at the end =       E012EEESE012EEEEEEEEEEE
  //                                    >!
  // new_ctrl after 1st memset = ????????EEEEEEEE???????
  //                                           >!
  // new_ctrl after 2nd memset = ????????EEEEEEEEEEEEEEE
  //                            >!
  // new_ctrl after 1st store =  E012EEEEEEEEEEEEEEEEEEE
  // new_ctrl after kSentinel =  E012EEESEEEEEEEEEEEEEEE
  //                                >!
  // new_ctrl after 2nd store =  E012EEESE012EEEEEEEEEEE

  // Example for growth capacity 7->15:
  // old_ctrl =                  0123456S0123456EEEEEEEE
  // new_ctrl at the end =       E0123456EEEEEEESE0123456EEEEEEE
  //                                    >!
  // new_ctrl after 1st memset = ????????EEEEEEEE???????????????
  //                                                   >!
  // new_ctrl after 2nd memset = ????????EEEEEEEE???????EEEEEEEE
  //                            >!
  // new_ctrl after 1st store =  E0123456EEEEEEEE???????EEEEEEEE
  // new_ctrl after kSentinel =  E0123456EEEEEEES???????EEEEEEEE
  //                                            >!
  // new_ctrl after 2nd store =  E0123456EEEEEEESE0123456EEEEEEE
}

void IncrementSmallSizeNonSoo(CommonFields& common,
                              const AllocPolicy& __restrict policy) {
  ABSL_SWISSTABLE_ASSERT(common.is_small());
  common.increment_size();
  SanitizerUnpoisonMemoryRegion(
      SingleSlotAddress</*kSooEnabled=*/false>(common), policy.slot_size);
}

void* Grow1To3AndPrepareInsert(CommonFields& common,
                               const PolicyFunctions& __restrict policy,
                               EncodedHashKey hasher, HashForKeyFn get_hash,
                               bool has_infoz, void* new_slots) {
  // TODO(b/413062340): Refactor to reuse more code with
  // GrowSooTableToNextCapacityAndPrepareInsert.
  ABSL_SWISSTABLE_ASSERT(common.capacity() == 1);
  ABSL_SWISSTABLE_ASSERT(!common.empty());
  constexpr size_t kOldCapacity = 1;
  constexpr size_t kNewCapacity = kInitialAllocatedCapacity;

  common.generate_new_seed();
  const size_t new_hash = HashForKey(common, hasher, get_hash);
  h2_t new_h2 = H2(new_hash);
  // Seed bits do not overlap H2, so `common.seed()` does not affect
  // `H2(orig_hash)`.
  size_t orig_hash =
      policy.hash_slot(policy.hash_fn(common), common.single_non_soo_slot());
  size_t offset = Resize1To3NewOffset(new_hash);
  ctrl_t* new_ctrl =
      static_cast<ctrl_t*>(new_slots) - NumControlBytes(kNewCapacity);
  InitializeThreeElementsControlBytes(H2(orig_hash), new_h2, offset, new_ctrl);

  // Read `old_slots` and `slot_size` after the hash calls to avoid keeping
  // them live across indirect calls.
  void* old_slots = common.single_non_soo_slot();
  // old_slots == old_ctrl in case of capacity == 1.
  ctrl_t* old_ctrl = static_cast<ctrl_t*>(old_slots);
  common.set_control(new_ctrl);
  const size_t slot_size = policy.slot_size;
  SanitizerPoisonMemoryRegion(new_slots, kNewCapacity * slot_size);

  void* old_element_target = NextSlot(new_slots, slot_size);
  // Compute `new_element_target_slot` before `transfer_n` to free up registers
  // of `new_slots` and `offset`.
  void* new_element_target_slot = SlotAddress(new_slots, offset, slot_size);
  SanitizerUnpoisonMemoryRegion(old_element_target, slot_size);
  TransferN(common, policy, old_element_target, old_slots, 1);
  SanitizerUnpoisonMemoryRegion(new_element_target_slot, slot_size);

  ABSL_SWISSTABLE_ASSERT(common.size() == 1);
  // Group `common` updates together so `inline_data_` is modified in a single
  // load-store sequence.
  common.set_capacity(kNewCapacity);
  common.InitGrowthLeftNoDeleted(kNewCapacity - 2, kNewCapacity);
  common.set_size(2);
  common.maybe_increment_generation_on_insert();

  if (ABSL_PREDICT_FALSE(has_infoz)) {
    ReportSingleGroupTableGrowthToInfoz(common, old_ctrl, new_hash);
  }
  // Deallocate after `ReportSingleGroupTableGrowthToInfoz`, because it reads
  // infoz from old_ctrl.
  DeallocBackingArrayImpl(common, *policy.alloc_policy, kOldCapacity, old_ctrl,
                          slot_size, has_infoz);
  return new_element_target_slot;
}

// Grows to next capacity and prepares insert for the given new_hash.
// Returns the offset of the new element.
void* GrowToNextCapacityAndPrepareInsert(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    size_t new_hash, size_t old_capacity) {
  ABSL_SWISSTABLE_ASSERT(common.capacity() == old_capacity);
  ABSL_SWISSTABLE_ASSERT(common.GetGrowthLeftTotalSlow(old_capacity) == 0);
  ABSL_SWISSTABLE_ASSERT(old_capacity > policy.alloc_policy->soo_capacity());
  ABSL_SWISSTABLE_ASSERT(!IsSmallCapacity(old_capacity));
  ABSL_ASSUME(old_capacity > kMaxSmallCapacity);

  const size_t slot_size = policy.slot_size;
  const AllocPolicy& alloc_policy = *policy.alloc_policy;
  size_t new_capacity = NextGrowthCapacity(old_capacity);
  // On 64-bit, every valid table has `max_cap >= ReservedSizeToCapacity(256)`
  // (303 for 16-wide and 8-wide groups), so small-table growths with
  // `new_capacity <= kMinMaxCapacity` can never hit `max_cap`. On 32-bit, this
  // evaluates to 0.
  constexpr size_t kMinMaxCapacity = MaxValidCapacity(
      /*key_size=*/1, (std::numeric_limits<decltype(policy.slot_size)>::max)());
  if (kMinMaxCapacity == 0 ||
      ABSL_PREDICT_FALSE(new_capacity > kMinMaxCapacity)) {
    const size_t max_cap = MaxValidCapacity(alloc_policy.key_size, slot_size);
    if (ABSL_PREDICT_FALSE(old_capacity >= max_cap)) {
      ABSL_RAW_LOG(FATAL, "Hash table capacity overflow.");
    }
    new_capacity = (std::min)(new_capacity, max_cap);
  }
  ABSL_SWISSTABLE_ASSERT(new_capacity <=
                         MaxValidCapacity(alloc_policy.key_size, slot_size));
  ABSL_SWISSTABLE_ASSERT(new_capacity > old_capacity);
  ABSL_ASSUME(new_capacity > kMaxSmallCapacity);

  const auto [new_ctrl, new_slots] = AllocBackingArray(
      common, alloc_policy, new_capacity, slot_size, common.has_infoz());
  // Read old `common` fields after allocation to avoid spilling them across
  // the call.
  ctrl_t* old_ctrl = common.control();
  void* old_slots = common.slot_array(old_capacity);
  const size_t old_size = common.size();

  // Group all `common` updates together so `inline_data_` is modified in a
  // single load-store sequence.
  common.set_capacity(new_capacity);
  common.set_control(new_ctrl);
  common.set_size(old_size + 1);
  common.maybe_increment_generation_on_insert();
  ResetGrowthLeft(new_capacity, old_size + 1, common);

  h2_t new_h2 = H2(new_hash);
  size_t total_probe_length = 0;
  FindInfo find_info;
  if (ABSL_PREDICT_TRUE(
          is_single_group(new_capacity) &&
          (sizeof(size_t) >= 8 || new_capacity > 2 * old_capacity))) {
    ABSL_SWISSTABLE_ASSERT(old_capacity < Group::kWidth / 2);
    ABSL_SWISSTABLE_ASSERT(new_capacity >= old_capacity + 2);
    SanitizerPoisonMemoryRegion(new_slots, new_capacity * slot_size);
    GrowIntoSingleGroupShuffleControlBytes(old_ctrl, old_capacity, new_ctrl,
                                           new_capacity);
    // We put the new element either at the beginning or at the end of the
    // table with approximately equal probability.
    const size_t offset = H1TopBit(new_hash) ? 0 : new_capacity - 1;

    ABSL_SWISSTABLE_ASSERT(IsEmpty(new_ctrl[offset]));
    SetCtrlInSingleGroupTable(new_capacity, new_ctrl, offset, new_h2,
                              slot_size);
    find_info = FindInfo{offset, 0};
    // Single-group tables with `old_capacity < Group::kWidth / 2` never have
    // tombstones and have `CapacityToGrowth(old_capacity) == old_capacity`, so
    // all old slots are full and can be transferred without checking control
    // bytes.
    ABSL_SWISSTABLE_ASSERT(old_size == old_capacity);
    void* target = NextSlot(new_slots, slot_size);
    SanitizerUnpoisonMemoryRegion(target, old_size * slot_size);
    TransferN(common, policy, target, old_slots, old_size);
  } else {
    ResetCtrl(new_capacity, new_ctrl, new_slots, slot_size);
    total_probe_length = FindNewPositionsAndTransferSlotsLargeDispatch(
        common, policy, old_ctrl, old_slots, old_capacity, new_ctrl);
    find_info = find_first_non_full(new_capacity, new_ctrl, new_hash);
    SetCtrl(new_capacity, new_ctrl, find_info.offset, new_h2, slot_size);
  }

  // Reload `has_infoz` to avoid spilling across the indirect call.
  const bool has_infoz = common.has_infoz();
  if (ABSL_PREDICT_FALSE(has_infoz)) {
    ReportGrowthToInfoz(common, old_ctrl, new_hash, total_probe_length,
                        find_info.probe_length);
  }
  // Deallocate after `ReportGrowthToInfoz`, because it reads infoz from
  // old_ctrl.
  DeallocBackingArrayImpl(common, alloc_policy, old_capacity, old_ctrl,
                          slot_size, has_infoz);
  return SlotAddress(new_slots, find_info.offset, slot_size);
}

}  // namespace

RawHashSetLayout RawHashSetLayout::CreateForSmallNonSooGrowth(
    size_t size, size_t slot_size, size_t slot_align_mask, bool has_infoz) {
  ABSL_SWISSTABLE_ASSERT(size <= 1);
  // Since OverflowMetadataSizeForCapacity is 0 for capacities 1 and 3, compute
  // metadata_size directly without MetadataBeforeControlSize to avoid its
  // ABSL_PREDICT_FALSE(has_infoz) branch and allow a branchless shift.
  static_assert(OverflowMetadataSizeForCapacity(1) == 0);
  static_assert(OverflowMetadataSizeForCapacity(3) == 0);
  const size_t metadata_size =
      (has_infoz ? sizeof(HashtablezInfoHandle) + sizeof(uint64_t) : 0) +
      NumGenerationBytes();

  static_assert(NumControlBytes(1) == 0);
  static_assert(kInitialAllocatedCapacity == 3);
  const size_t num_control_bytes =
      size * NumControlBytes(kInitialAllocatedCapacity);
  const size_t new_capacity = size * 2 + 1;
  const size_t slots_size = new_capacity * slot_size;
  ABSL_SWISSTABLE_ASSERT(metadata_size ==
                         MetadataBeforeControlSize(has_infoz, new_capacity));

  RawHashSetLayout layout(uninitialized_tag_t{});
  layout.slot_offset_ =
      AlignUpToMask(metadata_size + num_control_bytes, slot_align_mask);
  layout.control_offset_ = layout.slot_offset_ - num_control_bytes;
  layout.generation_offset_ = layout.control_offset_ - NumGenerationBytes();
  layout.alloc_size_ = layout.slot_offset_ + slots_size;
  return layout;
}

size_t RawHashSetLayout::ExpandForAllocatedBytes(
    size_t capacity, size_t max_capacity, size_t max_alloc_bytes,
    size_t slot_size, size_t slot_align_mask, bool has_infoz) {
  ABSL_SWISSTABLE_ASSERT(!IsSmallCapacity(capacity));
  ABSL_SWISSTABLE_ASSERT(IsValidCapacity(capacity));
  ABSL_SWISSTABLE_ASSERT(IsValidCapacity(max_capacity));
  ABSL_SWISSTABLE_ASSERT(capacity <= max_capacity);
  ABSL_SWISSTABLE_ASSERT(max_alloc_bytes >= alloc_size_);
  ABSL_SWISSTABLE_ASSERT((max_alloc_bytes & slot_align_mask) == 0);
  ABSL_SWISSTABLE_ASSERT(slot_size > 0);
  ABSL_SWISSTABLE_ASSERT(slot_align_mask < Group::kWidth);
  ABSL_SWISSTABLE_ASSERT(slot_align_mask < sizeof(uint64_t));

  const size_t extra_bytes = max_alloc_bytes - alloc_size_;
  if (!is_single_group(capacity)) {
    const size_t bytes_per_group = Group::kWidth * (slot_size + 1);
    if (extra_bytes < bytes_per_group) return capacity;
    const size_t max_extra = Group::kWidth * (extra_bytes / bytes_per_group);
    size_t new_capacity = (std::min)(capacity + max_extra, max_capacity);
    size_t extra_metadata = 0;
    if (ABSL_PREDICT_FALSE(!has_infoz && capacity < kMinCapacityWithSizeHi &&
                           new_capacity >= kMinCapacityWithSizeHi)) {
      // Crossing `kMinCapacityWithSizeHi` adds `sizeof(uint64_t)` overflow
      // metadata before control bytes. Since `slot_align` divides
      // `sizeof(uint64_t)` and `sizeof(uint64_t) < bytes_per_group`, stepping
      // back by at most one group is always sufficient.
      static_assert(Group::kWidth * 2 > sizeof(uint64_t));
      if (extra_bytes - (new_capacity - capacity) * (slot_size + 1) <
          sizeof(uint64_t)) {
        new_capacity -= Group::kWidth;
      }
      if (new_capacity >= kMinCapacityWithSizeHi) {
        extra_metadata = sizeof(uint64_t);
      }
    }
    if (new_capacity <= capacity) return capacity;
    const size_t extra = new_capacity - capacity;
    ABSL_SWISSTABLE_ASSERT((extra & (Group::kWidth - 1)) == 0);
    control_offset_ += extra_metadata;
    generation_offset_ += extra_metadata;
    slot_offset_ += extra + extra_metadata;
    alloc_size_ += extra * (slot_size + 1) + extra_metadata;
    ABSL_SWISSTABLE_ASSERT(alloc_size_ <= max_alloc_bytes);
    return new_capacity;
  }

  // Keep single-group allocations within a single group so small growths
  // (e.g., 7 -> 15) stay on `GrowIntoSingleGroupShuffleControlBytes` and
  // preserve tombstone-free single-group erasures.
  const size_t max_single = (std::min)(max_capacity, Group::kWidth - 1);
  if (capacity >= max_single || extra_bytes < slot_size) return capacity;
  // Since `slot_align_mask + 1` divides `max_alloc_bytes` and `slot_size`,
  // aligning `min_overhead + c` up cannot exceed
  // `max_alloc_bytes - c * slot_size` when the unaligned sum fits.
  const size_t min_overhead =
      MetadataBeforeControlSize(has_infoz, capacity) + 1 + NumClonedBytes();
  size_t new_capacity =
      (std::min)((max_alloc_bytes - min_overhead) / (slot_size + 1),
                 max_single);
  // `Group::kWidth / 2` has the same `CapacityToGrowth` as
  // `Group::kWidth / 2 - 1` while losing single-group shuffle growth and
  // doubling past `Group::kWidth - 1` on the next growth; step down by 1.
  if (new_capacity == Group::kWidth / 2) --new_capacity;
  if (new_capacity <= capacity) return capacity;
  *this = RawHashSetLayout(new_capacity, slot_size, slot_align_mask, has_infoz);
  ABSL_SWISSTABLE_ASSERT(alloc_size_ <= max_alloc_bytes);
  return new_capacity;
}

void* PrepareInsertSmallNonSoo(CommonFields& common,
                               const PolicyFunctions& __restrict policy,
                               EncodedHashKey hasher, HashForKeyFn get_hash) {
  ABSL_SWISSTABLE_ASSERT(common.is_small());
  ABSL_SWISSTABLE_ASSERT(!policy.alloc_policy->soo_enabled);
  const bool is_empty = common.empty_when_small();
  if (common.capacity() == 1 && is_empty) {
    common.maybe_increment_generation_on_insert();
    IncrementSmallSizeNonSoo(common, *policy.alloc_policy);
    // Compute before `RecordInsertMissCold` to avoid reloading `control_`.
    void* res = common.single_non_soo_slot();
    // Call NOINLINE function to move infoz instructions out of line.
    if (common.has_infoz()) {
      ReportInsertMissToInfozAndComputeHash(common, /*probe_length=*/0, hasher,
                                            get_hash);
    }
    return res;
  }

  const size_t size = is_empty ? 0 : 1;
  const size_t slot_size = policy.slot_size;
  const AllocPolicy& alloc_policy = *policy.alloc_policy;
  const size_t slot_align_mask = alloc_policy.slot_align_mask;
  const bool has_infoz =
      is_empty ? (alloc_policy.is_hashtablez_enabled && ShouldSampleNextTable())
               : common.has_infoz();
  void* new_slots =
      AllocBackingArray(common, alloc_policy,
                        RawHashSetLayout::CreateForSmallNonSooGrowth(
                            size, slot_size, slot_align_mask, has_infoz))
          .slots;
  if (is_empty) {
    // Growing from 0 to 1 capacity.
    ABSL_SWISSTABLE_ASSERT(common.capacity() == 0);
    constexpr size_t kNewCapacity = 1;
    common.set_capacity(kNewCapacity);
    common.set_control(static_cast<ctrl_t*>(new_slots));

    common.set_size(1);
    common.maybe_increment_generation_on_insert();

    if (ABSL_PREDICT_FALSE(has_infoz)) {
      ReportSingleElementTableGrowthToInfozAndForceSample(common, alloc_policy,
                                                          hasher, get_hash);
    }
    return new_slots;
  }
  return Grow1To3AndPrepareInsert(common, policy, hasher, get_hash, has_infoz,
                                  new_slots);
}

namespace {

// Called whenever the table needs to vacate empty slots either by removing
// tombstones via rehash or growth to next capacity.
ABSL_ATTRIBUTE_COLD ABSL_ATTRIBUTE_NOINLINE void*
RehashOrGrowToNextCapacityAndPrepareInsert(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    size_t new_hash, size_t cap) {
  ABSL_SWISSTABLE_ASSERT(!common.GetGrowthInfoLowerBound().HasNoDeleted());
  ABSL_SWISSTABLE_ASSERT(common.capacity() == cap);
  ABSL_ASSUME(cap > 0);
  // Do these calculations in 64-bit to avoid overflow. Also drop deletes in
  // place if the table is already at its maximum valid capacity and still has
  // tombstones (`size < CapacityToGrowth(cap)`).
  if (common.size() * uint64_t{32} <= cap * uint64_t{25} ||
      (ABSL_PREDICT_FALSE(cap >= MaxValidCapacity(policy.alloc_policy->key_size,
                                                  policy.slot_size)) &&
       common.size() < CapacityToGrowth(cap))) {
    // Squash DELETED without growing if there is enough capacity.
    //
    // Rehash in place if the current size is <= 25/32 of capacity.
    // Rationale for such a high factor: 1) DropDeletesWithoutResize() is
    // faster than resize, and 2) it takes quite a bit of work to add
    // tombstones.  In the worst case, seems to take approximately 4
    // insert/erase pairs to create a single tombstone and so if we are
    // rehashing because of tombstones, we can afford to rehash-in-place as
    // long as we are reclaiming at least 1/8 the capacity without doing more
    // than 2X the work.  (Where "work" is defined to be size() for rehashing
    // or rehashing in place, and 1 for an insert or erase.)  But rehashing in
    // place is faster per operation than inserting or even doubling the size
    // of the table, so we actually afford to reclaim even less space from a
    // resize-in-place.  The decision is to rehash in place if we can reclaim
    // at about 1/8th of the usable capacity (specifically 3/28 of the
    // capacity) which means that the total cost of rehashing will be a small
    // fraction of the total work.
    //
    // Here is output of an experiment using the BM_CacheInSteadyState
    // benchmark running the old case (where we rehash-in-place only if we can
    // reclaim at least 7/16*capacity) vs. this code (which rehashes in place
    // if we can recover 3/32*capacity).
    //
    // Note that although in the worst-case number of rehashes jumped up from
    // 15 to 190, but the number of operations per second is almost the same.
    //
    // Abridged output of running BM_CacheInSteadyState benchmark from
    // raw_hash_set_benchmark.   N is the number of insert/erase operations.
    //
    //      | OLD (recover >= 7/16        | NEW (recover >= 3/32)
    // size |    N/s LoadFactor NRehashes |    N/s LoadFactor NRehashes
    //  448 | 145284       0.44        18 | 140118       0.44        19
    //  493 | 152546       0.24        11 | 151417       0.48        28
    //  538 | 151439       0.26        11 | 151152       0.53        38
    //  583 | 151765       0.28        11 | 150572       0.57        50
    //  628 | 150241       0.31        11 | 150853       0.61        66
    //  672 | 149602       0.33        12 | 150110       0.66        90
    //  717 | 149998       0.35        12 | 149531       0.70       129
    //  762 | 149836       0.37        13 | 148559       0.74       190
    //  807 | 149736       0.39        14 | 151107       0.39        14
    //  852 | 150204       0.42        15 | 151019       0.42        15
    return DropDeletesWithoutResizeAndPrepareInsert(common, policy, new_hash,
                                                    cap);
  } else {
    // Otherwise grow the container.
    return GrowToNextCapacityAndPrepareInsert(common, policy, new_hash, cap);
  }
}

// Slow path for PrepareInsertLarge that is called when the table has deleted
// slots or need to be resized or rehashed.
ABSL_ATTRIBUTE_NOINLINE
void* PrepareInsertLargeSlow(CommonFields& common,
                             const PolicyFunctions& __restrict policy,
                             size_t hash) {
  const size_t cap = common.capacity();
  ABSL_ASSUME(cap > kMaxSmallCapacity);
  GrowthInfoLowerBound growth_info_lower_bound =
      common.RebalanceGrowthLeftLowerBound(cap);
  if (ABSL_PREDICT_TRUE(
          growth_info_lower_bound.HasNoGrowthLeftAndNoDeleted())) {
    // Table without deleted slots (>95% cases) that needs to be resized.
    return GrowToNextCapacityAndPrepareInsert(common, policy, hash, cap);
  }
  if (ABSL_PREDICT_FALSE(
          growth_info_lower_bound.HasNoGrowthLeftAndHaveDeleted())) {
    // Table with deleted slots that needs to be rehashed or resized.
    return RehashOrGrowToNextCapacityAndPrepareInsert(common, policy, hash,
                                                      cap);
  }
  // Covers two cases:
  // 1. Table with deleted slots that has space for the inserting element.
  // 2. Table without deleted slots that has space and GrowthInfoView was
  //    rebalanced.
  const size_t slot_size = policy.slot_size;
  ctrl_t* ctrl = common.control();
  FindInfo target = find_first_non_full(cap, ctrl, hash);
  // Read `ctrl` before updating `common` so the updates coalesce.
  common.OverwriteControlAsFull(ctrl[target.offset]);
  common.increment_size();
  common.maybe_increment_generation_on_insert();
  // Compute before `SetCtrl*` to avoid reloading `control_`.
  void* res = SlotAddress(common.slot_array(cap), target.offset, slot_size);
  SetCtrl(cap, ctrl, target.offset, H2(hash), slot_size);
  if (common.has_infoz()) {
    ReportInsertMissToInfoz(common, target.probe_length, hash);
  }
  return res;
}

// Resizes empty non-allocated SOO table to `kInitialAllocatedCapacity`,
// forces the table to be sampled and prepares the insert.
// SOO tables need to switch from SOO to heap in order to store the infoz.
// Requires:
//   1. `c.capacity() == SooCapacity()`.
//   2. `c.empty()`.
ABSL_ATTRIBUTE_NOINLINE void*
GrowEmptySooTableToNextCapacityForceSamplingAndPrepareInsert(
    CommonFields& common, const AllocPolicy& __restrict policy,
    EncodedHashKey hasher, HashForKeyFn get_hash) {
  constexpr size_t kNewCapacity = kInitialAllocatedCapacity;
  ResizeEmptyNonAllocatedTableImpl(common, policy, kNewCapacity,
                                   /*force_infoz=*/true);
  ABSL_SWISSTABLE_ASSERT(common.capacity() == kNewCapacity);
  common.IncrementSizeAndOverwriteEmptyAsFull();
  common.maybe_increment_generation_on_insert();
  const size_t new_hash = HashForKey(common, hasher, get_hash);
  const size_t slot_size = policy.slot_size;
  // Compute before `SetCtrl*` to avoid reloading `control_`.
  void* res =
      SlotAddress(common.slot_array(kNewCapacity), SooSlotIndex(), slot_size);
  SetCtrlInSingleGroupTable(kNewCapacity, common.control(), SooSlotIndex(),
                            H2(new_hash), slot_size);
  if (common.has_infoz()) {
    ReportInsertMissToInfoz(common, /*probe_length=*/0, new_hash);
  }
  return res;
}

// Resizes empty non-allocated table to fit `new_size` elements and records the
// reservation if sampled.
// Requires:
//   1. `common.capacity() == alloc_policy.soo_capacity()`.
//   2. `common.empty()`.
//   3. `new_size > alloc_policy.soo_capacity()`.
void ReserveEmptyNonAllocatedTable(CommonFields& common,
                                   const AllocPolicy& __restrict alloc_policy,
                                   size_t new_size) {
  ValidateMaxSize(new_size, alloc_policy.key_size, alloc_policy.slot_size);
  ABSL_ASSUME(new_size > 0);
  ResizeEmptyNonAllocatedTableImpl(common, alloc_policy,
                                   ReservedSizeToCapacity(new_size),
                                   /*force_infoz=*/false);
  // This is after resize, to ensure that we have completed the allocation
  // and have potentially sampled the hashtable.
  if (common.has_infoz()) {
    ReportReserveToInfoz(common, new_size);
  }
}

// Type erased version of raw_hash_set::reserve for tables that have an
// allocated backing array.
//
// Requires:
//   1. `c.capacity() > policy.soo_capacity()` OR `!c.empty()`.
// Reserving already allocated tables is considered to be a rare case.
ABSL_ATTRIBUTE_NOINLINE void ReserveAllocatedTable(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    size_t new_size) {
  ABSL_SWISSTABLE_ASSERT(common.capacity() >
                             policy.alloc_policy->soo_capacity() ||
                         !common.empty());
  ValidateMaxSize(new_size, policy.alloc_policy->key_size, policy.slot_size);
  ABSL_ASSUME(new_size > 0);
  ResizeTableWithSeedChangeImpl(common, policy,
                                ReservedSizeToCapacity(new_size),
                                /*force_sample_soo=*/false);
  if (common.has_infoz()) {
    ReportReserveToInfoz(common, new_size);
  }
}

// Grows a full SOO table to `kInitialAllocatedCapacity` and forces it to be
// sampled. SOO tables need to switch from SOO to heap in order to store the
// infoz. No-op if sampling is disabled or not possible.
void GrowFullSooTableToNextCapacityForceSampling(
    CommonFields& common, const PolicyFunctions& __restrict policy) {
  AssertFullSoo(common, *policy.alloc_policy);
  ResizeTableWithSeedChangeImpl(common, policy, kInitialAllocatedCapacity,
                                /*force_sample_soo=*/true);
}

// Returns the target capacity for shrinking an allocated table, or `nullopt` if
// already minimal (`cap <= soo_capacity`, or a sampled SOO table at or below
// `kInitialAllocatedCapacity`).
ABSL_ATTRIBUTE_NOINLINE std::optional<size_t> FindCompactTargetCapacity(
    CommonFields& common, const AllocPolicy& __restrict policy) {
  const size_t cap = common.capacity();
  const size_t soo_capacity = policy.soo_capacity();
  if (cap <= soo_capacity) return std::nullopt;
  const size_t size = common.size();
  if (size > soo_capacity) return ReservedSizeToCapacity(size);
  if (soo_capacity == 0 || !common.infoz().IsSampled()) return soo_capacity;
  if (cap <= kInitialAllocatedCapacity) return std::nullopt;
  return kInitialAllocatedCapacity;
}

bool HasSufficientReclaimSavings(const CommonFields& common,
                                 const AllocPolicy& __restrict policy,
                                 size_t target_cap) {
  const size_t cap = common.capacity();
  const size_t soo_capacity = policy.soo_capacity();
  if (target_cap <= soo_capacity) return true;
  // Require `cap` to exceed a full 2x growth step above `target_cap` in both
  // capacity and estimated allocation size so strictly expanding tables never
  // compact and amortized O(1) holds. Sampled SOO tables with
  // `size <= soo_capacity` shrink whenever estimated bytes decrease.
  const size_t min_cap = common.size() <= soo_capacity
                             ? target_cap
                             : AlignCapacityUp(2 * target_cap + 1);
  if (cap <= min_cap) return false;
  return true;
}

ABSL_ATTRIBUTE_NOINLINE void CompactToTargetCapacity(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    size_t target_cap) {
  const size_t cap = common.capacity();
  const AllocPolicy& alloc_policy = *policy.alloc_policy;
  const size_t soo_capacity = alloc_policy.soo_capacity();
  ABSL_SWISSTABLE_ASSERT(cap > soo_capacity);
  if (target_cap <= soo_capacity) {
    if (common.empty()) {
      if (common.has_infoz()) {
        ReportCompactionToInfoz(common, alloc_policy, cap, /*new_capacity=*/0);
      }
      ClearBackingArrayNoReuse(common, alloc_policy);
    } else {
      // Reducing from heap capacity to inline SOO (unsampled).
      const size_t slot_size = policy.slot_size;
      ABSL_SWISSTABLE_ASSERT(slot_size <= sizeof(HeapOrSoo));
      ABSL_SWISSTABLE_ASSERT(alloc_policy.slot_align_mask < alignof(HeapOrSoo));
      ABSL_SWISSTABLE_ASSERT(!IsSmallCapacity(cap));
      HeapOrSoo tmp_slot;
      size_t begin_offset = FindFirstFullSlot(0, cap, common.control());
      TransferN(common, policy, &tmp_slot,
                SlotAddress(common.slot_array(cap), begin_offset, slot_size),
                1);
      ClearBackingArrayNoReuse(common, alloc_policy);
      TransferN(common, policy, common.soo_data(), &tmp_slot, 1);
      common.set_full_soo();
    }
    // Avoid resampling on the next 0->1 transition after shrinking to SOO.
    if (soo_capacity > 0) common.set_soo_has_tried_sampling();
    return;
  }
  ResizeTableWithSeedChangeImpl(common, policy, target_cap,
                                /*force_sample_soo=*/false);
  if (common.has_infoz()) {
    ReportCompactionToInfoz(common, alloc_policy, cap, common.capacity());
  }
}

}  // namespace

void ResizeAllocatedTableWithSeedChange(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    size_t new_capacity) {
  ABSL_SWISSTABLE_ASSERT(common.capacity() >
                         policy.alloc_policy->soo_capacity());
  ResizeTableWithSeedChangeImpl(common, policy, new_capacity,
                                /*force_sample_soo=*/false);
}

// Resizes a full SOO table to `kInitialAllocatedCapacity`.
template <size_t SooSlotMemcpySize, bool TransferUsesMemcpy>
void* GrowSooTableToNextCapacityAndPrepareInsert(
    CommonFields& common, const PolicyFunctions& __restrict policy,
    EncodedHashKey hasher, HashForKeyFn get_hash, bool force_sampling) {
  AssertSoo(common, *policy.alloc_policy);
  if (ABSL_PREDICT_FALSE(force_sampling)) {
    // The table is empty, it is only used for forced sampling of SOO tables.
    return GrowEmptySooTableToNextCapacityForceSamplingAndPrepareInsert(
        common, *policy.alloc_policy, hasher, get_hash);
  }
  ABSL_SWISSTABLE_ASSERT(common.size() == policy.alloc_policy->soo_capacity());
  static constexpr size_t kNewCapacity = kInitialAllocatedCapacity;
  // Generate the seed and compute hashes before `AllocBackingArray` so
  // `hasher`, `get_hash`, and `new_ctrl`/`new_slots` do not need to be spilled
  // across calls.
  common.generate_new_seed();
  // Seed bits do not overlap H2; apply `common.seed()` after
  // `AllocBackingArray` so only one hash value stays live across calls.
  const size_t unseeded_new_hash = get_hash(hasher);
  const h2_t soo_slot_h2 =
      H2(policy.hash_slot(policy.hash_fn(common), common.soo_data()));

  // Since the table is not empty, it will not be sampled.
  // The decision to sample was already made during the first insertion.
  //
  // We do not set control and slots in CommonFields yet to avoid overriding
  // SOO data.
  const AllocPolicy& alloc_policy = *policy.alloc_policy;
  const size_t slot_size = policy.slot_size;
  // Keep this hot 1->3 SOO growth path fixed at `kNewCapacity` so it can use
  // `InitializeThreeElementsControlBytes` (TCMalloc has 0 extra slots for
  // `slot_size >= 4` at capacity 3).
  const auto [new_ctrl, new_slots] = AllocBackingArray(
      common, alloc_policy,
      RawHashSetLayout(kNewCapacity, slot_size, alloc_policy.slot_align_mask,
                       /*has_infoz=*/false));
  // Group `common` updates together after `AllocBackingArray` so `inline_data_`
  // is modified in a single load-store sequence.
  common.set_capacity(kNewCapacity);
  common.InitGrowthLeftNoDeleted(kNewCapacity - 2, kNewCapacity);
  common.set_size(2);
  common.maybe_increment_generation_on_insert();

  const size_t new_hash = ApplySeed(unseeded_new_hash, common.seed());
  const size_t offset = Resize1To3NewOffset(new_hash);
  InitializeThreeElementsControlBytes(soo_slot_h2, H2(new_hash), offset,
                                      new_ctrl);

  SanitizerPoisonMemoryRegion(new_slots, slot_size * kNewCapacity);
  void* target_slot = SlotAddress(new_slots, SooSlotIndex(), slot_size);
  void* new_slot = SlotAddress(new_slots, offset, slot_size);
  SanitizerUnpoisonMemoryRegion(target_slot, slot_size);
  if constexpr (TransferUsesMemcpy) {
    // Target slot is placed at index 1, but capacity is at
    // minimum 3. So we are allowed to copy at least twice as much
    // memory.
    static_assert(SooSlotIndex() == 1);
    static_assert(SooSlotMemcpySize > 0);
    static_assert(SooSlotMemcpySize <= MaxSooSlotSize());
    ABSL_SWISSTABLE_ASSERT(SooSlotMemcpySize <= 2 * slot_size);
    ABSL_SWISSTABLE_ASSERT(SooSlotMemcpySize >= slot_size);
    void* next_slot = SlotAddress(target_slot, 1, slot_size);
    SanitizerUnpoisonMemoryRegion(next_slot, SooSlotMemcpySize - slot_size);
    std::memcpy(target_slot, common.soo_data(), SooSlotMemcpySize);
    SanitizerPoisonMemoryRegion(next_slot, SooSlotMemcpySize - slot_size);
  } else {
    static_assert(SooSlotMemcpySize == 0);
    ABSL_SWISSTABLE_ASSERT(policy.transfer_n != nullptr);
    policy.transfer_n(&common, target_slot, common.soo_data(), 1);
  }
  common.set_control(new_ctrl);

  // Full SOO table couldn't be sampled. If SOO table is sampled, it would
  // have been resized to the next capacity.
  ABSL_SWISSTABLE_ASSERT(!common.infoz().IsSampled());
  SanitizerUnpoisonMemoryRegion(new_slot, slot_size);
  return new_slot;
}

void Rehash(CommonFields& common, const PolicyFunctions& __restrict policy,
            size_t n) {
  common.AssertNotDebugCapacity();
  const AllocPolicy& alloc_policy = *policy.alloc_policy;
  // n == 0 unconditionally rehashes as per the standard.
  if (n == 0) {
    common.clear_reservation();
    if (std::optional<size_t> target_cap =
            FindCompactTargetCapacity(common, alloc_policy)) {
      CompactToTargetCapacity(common, policy, *target_cap);
    }
    return;
  }
  const size_t cap = common.capacity();
  const size_t new_capacity =
      (std::max)(AlignCapacityUp(n), ReservedSizeToCapacity(common.size()));
  ValidateMaxCapacity(new_capacity, alloc_policy.key_size, policy.slot_size);
  if (new_capacity > cap) {
    if (cap == alloc_policy.soo_capacity() && common.empty()) {
      ResizeEmptyNonAllocatedTableImpl(common, alloc_policy, new_capacity,
                                       /*force_infoz=*/false);
    } else {
      ResizeTableWithSeedChangeImpl(common, policy, new_capacity,
                                    /*force_sample_soo=*/false);
    }
  }
  // Report after resize so any new sampling has completed. Also record when
  // `new_capacity <= cap` so sampled SOO tables report leaving SOO capacity.
  if (common.has_infoz()) {
    ReportReserveToInfoz(common, n);
  }
}

void ReclaimExcessCapacityImpl(CommonFields& common,
                               const PolicyFunctions& __restrict policy) {
  common.AssertNotDebugCapacity();
  if (!common.empty() && is_single_group(common.capacity())) return;
  const AllocPolicy& alloc_policy = *policy.alloc_policy;
  if (std::optional<size_t> target_cap =
          FindCompactTargetCapacity(common, alloc_policy);
      target_cap &&
      HasSufficientReclaimSavings(common, alloc_policy, *target_cap)) {
    common.clear_reservation();
    CompactToTargetCapacity(common, policy, *target_cap);
  }
}

void Copy(CommonFields& common, const PolicyFunctions& __restrict policy,
          const CommonFields& other,
          void (*copy_fn)(void* set, void* dst, const void* src)) {
  other.AssertNotDebugCapacity();
  const size_t size = other.size();
  if (size == 0) return;
  const AllocPolicy& alloc_policy = *policy.alloc_policy;
  const size_t soo_capacity = alloc_policy.soo_capacity();
  const size_t slot_size = policy.slot_size;
  const bool soo_enabled = alloc_policy.soo_enabled;
  if (size == 1) {
    if (soo_enabled) {
      common.set_full_soo();
    } else {
      ReserveEmptyNonAllocatedTable(common, alloc_policy, 1);
      IncrementSmallSizeNonSoo(common, alloc_policy);
    }
    const size_t other_capacity = other.capacity();
    const void* other_slot =
        other_capacity <= soo_capacity ? other.soo_data()
        : IsSmallCapacity(other_capacity)
            ? other.single_non_soo_slot()
            : SlotAddress(other.slot_array(other_capacity),
                          FindFirstFullSlot(0, other_capacity, other.control()),
                          slot_size);
    copy_fn(&common,
            soo_enabled ? common.soo_data()
                        : SingleSlotAddress</*kSooEnabled=*/false>(common),
            other_slot);

    if (soo_enabled) {
      if (alloc_policy.is_hashtablez_enabled && ShouldSampleNextTable()) {
        GrowFullSooTableToNextCapacityForceSampling(common, policy);
      }
    } else {
      common.infoz().RecordStorageChanged(1, 1);
    }
    return;
  }

  ReserveEmptyNonAllocatedTable(common, alloc_policy, size);
  auto infoz = common.infoz();
  const size_t other_cap = other.capacity();
  ABSL_SWISSTABLE_ASSERT(other_cap > soo_capacity);
  const size_t cap = common.capacity();
  ABSL_SWISSTABLE_ASSERT(cap > soo_capacity);
  ABSL_ASSUME(cap > kMaxSmallCapacity);
  size_t offset = cap;
  const void* hash_fn = policy.hash_fn(common);
  auto hasher = policy.hash_slot;
  const PerTableSeed seed = common.seed();
  void* target_slot_array = common.slot_array(cap);
  auto copy_slot = [&](const ctrl_t*, void* that_slot) {
    // The table is guaranteed to be empty, so we can do faster than
    // a full `insert`.
    const size_t unseeded = (*hasher)(hash_fn, that_slot);
    const size_t hash = ApplySeed(unseeded, seed);
    ctrl_t* ctrl = common.control();
    FindInfo target = find_first_non_full(cap, ctrl, hash);
    offset = target.offset;
    SetCtrl(cap, ctrl, offset, H2(hash), slot_size);
    infoz.RecordInsertMiss(unseeded, target.probe_length);
    copy_fn(&common, SlotAddress(target_slot_array, offset, slot_size),
            that_slot);
    common.maybe_increment_generation_on_insert();
  };
  if constexpr (kIsDebug) {
    IterateOverFullSlotsImpl(other, slot_size, copy_slot);
  } else {
    IterateOverFullSlotsImpl(other.control(), other.slot_array(other_cap),
                             other_cap, slot_size, copy_slot);
  }
  ABSL_SWISSTABLE_ASSERT(common.empty());
  common.set_size(size);
  ResetGrowthLeft(cap, size, common);
}

void ReserveTableToFitNewSize(CommonFields& common,
                              const PolicyFunctions& __restrict policy,
                              size_t new_size) {
  common.AssertNotDebugCapacity();
  const AllocPolicy& alloc_policy = *policy.alloc_policy;
  new_size =
      std::min(new_size, MaxValidSize(alloc_policy.key_size, policy.slot_size));
  common.update_for_reserve(new_size);
  ABSL_SWISSTABLE_ASSERT(new_size > alloc_policy.soo_capacity());
  const size_t cap = common.capacity();
  if (ABSL_PREDICT_TRUE(common.empty() && cap <= alloc_policy.soo_capacity())) {
    return ReserveEmptyNonAllocatedTable(common, alloc_policy, new_size);
  }

  ABSL_SWISSTABLE_ASSERT(!common.empty() || cap > alloc_policy.soo_capacity());
  ABSL_SWISSTABLE_ASSERT(cap > 0);
  const size_t max_size_before_growth =
      IsSmallCapacity(cap) ? cap
                           : common.size() + common.GetGrowthLeftTotalSlow(cap);
  if (new_size <= max_size_before_growth) {
    if (common.has_infoz()) {
      ReportReserveToInfoz(common, new_size);
    }
    return;
  }
  ReserveAllocatedTable(common, policy, new_size);
}

namespace {
void* PrepareInsertLargeImpl(CommonFields& common,
                             const PolicyFunctions& __restrict policy,
                             size_t hash,
                             Group::NonIterableBitMaskType mask_empty,
                             size_t target_group_offset) {
  ABSL_SWISSTABLE_ASSERT(!common.is_small());
  // When there are no deleted slots in the table
  // and growth_left is positive, we can insert at the first
  // empty slot in the probe sequence (target).
  if (ABSL_PREDICT_FALSE(
          !common.GetGrowthInfoLowerBound().HasNoDeletedAndGrowthLeft())) {
    return PrepareInsertLargeSlow(common, policy, hash);
  }
  common.IncrementSizeAndOverwriteEmptyAsFull();
  common.maybe_increment_generation_on_insert();
  const ProbeCapacity probe_capacity(common.capacity_impl());
  const size_t cap = probe_capacity.capacity();
  ABSL_ASSUME(cap > kMaxSmallCapacity);
  target_group_offset =
      probe_capacity.Wrap(target_group_offset + mask_empty.LowestBitSet());
  const size_t slot_size = policy.slot_size;
  // Compute before `SetCtrl` to avoid reloading `control_`.
  void* res =
      SlotAddress(common.slot_array(cap), target_group_offset, slot_size);
  SetCtrl(cap, common.control(), target_group_offset, H2(hash), slot_size);
  // Call NOINLINE function to move infoz instructions out of line.
  if (common.has_infoz()) {
    return ReportInsertMissToInfozAndGetSlot(common, slot_size, hash,
                                             target_group_offset);
  }
  return res;
}
}  // namespace

void* PrepareInsertLarge(CommonFields& common,
                         const PolicyFunctions& __restrict policy, size_t hash,
                         Group::NonIterableBitMaskType mask_empty,
                         size_t target_group_offset) {
  // NOLINTNEXTLINE(misc-static-assert)
  ABSL_SWISSTABLE_ASSERT(!SwisstableGenerationsEnabled());
  return PrepareInsertLargeImpl(common, policy, hash, mask_empty,
                                target_group_offset);
}

void* PrepareInsertLargeGenerationsEnabled(
    CommonFields& common, const PolicyFunctions& __restrict policy, size_t hash,
    Group::NonIterableBitMaskType mask_empty, size_t target_group_offset,
    EncodedHashKey hasher, HashForKeyFn recompute_hash) {
  // NOLINTNEXTLINE(misc-static-assert)
  ABSL_SWISSTABLE_ASSERT(SwisstableGenerationsEnabled());
  const size_t cap = common.capacity();
  const size_t growth_left = common.GetGrowthLeftTotalSlow(cap);
  // As an optimization, we avoid calling ShouldRehashForBugDetection if we
  // will end up rehashing anyways.
  if (growth_left > 0 && common.should_rehash_for_bug_detection_on_insert()) {
    // Move to a different heap allocation in order to detect bugs.
    ResizeAllocatedTableWithSeedChange(common, policy, cap);
    hash = HashForKey(common, hasher, recompute_hash);
    FindInfo target_group;
    std::tie(target_group, mask_empty) =
        find_first_non_full_group(common, hash);
    target_group_offset = target_group.offset;
  }
  return PrepareInsertLargeImpl(common, policy, hash, mask_empty,
                                target_group_offset);
}

namespace {
// Returns true if the following is true
// 1. OptimalMemcpySizeForSooSlotTransfer(left) >
//    OptimalMemcpySizeForSooSlotTransfer(left - 1)
// 2. OptimalMemcpySizeForSooSlotTransfer(left) are equal for all i in [left,
// right].
// This function is used to verify that we have all the possible template
// instantiations for GrowFullSooTableToNextCapacity.
// With this verification the problem may be detected at compile time instead of
// link time.
constexpr bool VerifyOptimalMemcpySizeForSooSlotTransferRange(size_t left,
                                                              size_t right) {
  size_t optimal_size_for_range = OptimalMemcpySizeForSooSlotTransfer(left);
  if (optimal_size_for_range <= OptimalMemcpySizeForSooSlotTransfer(left - 1)) {
    return false;
  }
  for (size_t i = left + 1; i <= right; ++i) {
    if (OptimalMemcpySizeForSooSlotTransfer(i) != optimal_size_for_range) {
      return false;
    }
  }
  return true;
}
}  // namespace

// We need to instantiate ALL possible template combinations because we define
// the function in the cc file.
template void* GrowSooTableToNextCapacityAndPrepareInsert<0, false>(
    CommonFields&, const PolicyFunctions&, EncodedHashKey, HashForKeyFn, bool);
template void* GrowSooTableToNextCapacityAndPrepareInsert<
    OptimalMemcpySizeForSooSlotTransfer(1), true>(CommonFields&,
                                                  const PolicyFunctions&,
                                                  EncodedHashKey, HashForKeyFn,
                                                  bool);

static_assert(VerifyOptimalMemcpySizeForSooSlotTransferRange(2, 3));
template void* GrowSooTableToNextCapacityAndPrepareInsert<
    OptimalMemcpySizeForSooSlotTransfer(3), true>(CommonFields&,
                                                  const PolicyFunctions&,
                                                  EncodedHashKey, HashForKeyFn,
                                                  bool);

#if UINTPTR_MAX == UINT32_MAX
static_assert(MaxSooSlotSize() == 4);
static_assert(VerifyOptimalMemcpySizeForSooSlotTransferRange(2, 4));
#else
static_assert(VerifyOptimalMemcpySizeForSooSlotTransferRange(4, 8));
template void* GrowSooTableToNextCapacityAndPrepareInsert<
    OptimalMemcpySizeForSooSlotTransfer(8), true>(CommonFields&,
                                                  const PolicyFunctions&,
                                                  EncodedHashKey, HashForKeyFn,
                                                  bool);
static_assert(MaxSooSlotSize() == 8);
#endif

template void DeallocateBackingArray<kStandardBackingArrayAlignment,
                                     std::allocator<char>>(void* alloc,
                                                           void* backing_array,
                                                           size_t n);

template void Clear</*kSooEnabled=*/true>(CommonFields& c,
                                          const AllocPolicy& policy,
                                          DestroySlotFn destroy_slot);
template void Clear</*kSooEnabled=*/false>(CommonFields& c,
                                           const AllocPolicy& policy,
                                           DestroySlotFn destroy_slot);

template void Destruct</*kSooEnabled=*/true>(CommonFields& c,
                                             const DtorPolicy& policy,
                                             DeallocBackingArrayFn dealloc,
                                             void* alloc);
template void Destruct</*kSooEnabled=*/true>(CommonFields& c,
                                             const DtorPolicy& policy,
                                             DeallocBackingArrayFn dealloc);
template void Destruct</*kSooEnabled=*/true>(CommonFields& c,
                                             const DtorPolicy& policy);
template void Destruct</*kSooEnabled=*/false>(CommonFields& c,
                                              const DtorPolicy& policy,
                                              DeallocBackingArrayFn dealloc,
                                              void* alloc);
template void Destruct</*kSooEnabled=*/false>(CommonFields& c,
                                              const DtorPolicy& policy,
                                              DeallocBackingArrayFn dealloc);
template void Destruct</*kSooEnabled=*/false>(CommonFields& c,
                                              const DtorPolicy& policy);

// Extern template instantiation for inline functions.
template void AssertIsFull(const ctrl_t* const& ctrl, const void* slot,
                           GenerationType generation,
                           const GenerationType* generation_ptr,
                           const char* operation);
template void AssertIsValidForComparison(const ctrl_t* const& ctrl,
                                         const void* slot,
                                         GenerationType generation,
                                         const GenerationType* generation_ptr);
template bool AreItersFromSameContainer(const ctrl_t* const& ctrl_a,
                                        const ctrl_t* const& ctrl_b,
                                        const void* slot_a, const void* slot_b);
template void AssertSameContainer(const ctrl_t* const& ctrl_a,
                                  const ctrl_t* const& ctrl_b,
                                  const void* slot_a, const void* slot_b,
                                  const GenerationType* generation_ptr_a,
                                  const GenerationType* generation_ptr_b);

}  // namespace container_internal
ABSL_NAMESPACE_END
}  // namespace absl
