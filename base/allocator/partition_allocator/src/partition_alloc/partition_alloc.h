// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_PARTITION_ALLOC_H_
#define PARTITION_ALLOC_PARTITION_ALLOC_H_

#include "partition_alloc/build_config.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_oom.h"
#include "partition_alloc/partition_root.h"

// *** HOUSEKEEPING RULES ***
//
// Throughout PartitionAlloc code, we avoid generic variable names like `ptr` or
// `address` and prefer names like `object` and `slot_start` to keep the
// "object" and "slot" worlds distinct:
// - "Object" is the memory handed to the caller via `Alloc()`, `Free()`, etc.,
//   contained within a slot and possibly surrounded by PartitionAlloc extras.
// - "Slot" is PartitionAlloc's indivisible allocation unit.
//
// Under Memory Tagging Extension (MTE), pointers carry a hardware tag in their
// upper bits while integer addresses do not. Use these four types consistently:
//
// 1. `T*` / `void*` (tagged pointer):
//    Any dereferenceable object or in-slot structure (`FreelistEntry*`,
//    `InSlotMetadata*`). Carries the allocation's MTE tag.
//
// 2. `SlotStart` / `UntaggedSlotStart` (slot-start boundary):
//    Use when the "start of a slot" invariant matters. `SlotStart` carries the
//    tag (e.g. from `Free(object)` or the freelist) and has no `.value()`;
//    convert it to a pointer via `ToObject<T>()` or `Offset<T>(n)`, or strip
//    its tag via `StripTag()`. `UntaggedSlotStart` is used when computing a
//    slot boundary from span/page math without forcing a memory-tag load
//    (`LDG`); attach a known tag via `WithTag(tag)`, mark an untagged slot via
//    `WithoutTag()`, or load from MTE tag RAM via `LoadTagFromMemory()`.
//
// 3. `tagging::UntaggedAddr` (tag-stripped boundary receipt):
//    Returned by `tagging::StripTag(ptr)` and required at internal pool,
//    reservation-table, and metadata lookup entry points so callers cannot
//    accidentally pass a tagged pointer cast to `uintptr_t`.
//
// 4. `uintptr_t` (internal untagged address math):
//    Used inside page, super-page, extent, and offset arithmetic. Unwrap
//    `UntaggedAddr` or `UntaggedSlotStart` with `.value()` for bit-masking and
//    alignment math; wrap known-untagged page bases at lookup boundaries with
//    `UntaggedAddr::FromUntaggedValue(addr)`.
//
// Golden rules:
// - Never write `reinterpret_cast<uintptr_t>(ptr)`: strip general/inner
//   pointers with `tagging::StripTag(ptr)` and slot-start pointers with
//   `SlotStart`. Note that x86-64 DCHECK top-byte poisoning only covers
//   `SlotStart` and pool offsets, not raw `T*` pointers.
// - Never store a tagged address in `uintptr_t`.

namespace partition_alloc {

PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void PartitionAllocGlobalInit(OomFunction on_out_of_memory);
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void PartitionAllocGlobalUninitForTesting();

#if PA_BUILDFLAG(IS_ANDROID)
// Lets the allocator fast path keep its per-thread state pointer in Bionic's
// TLS_SLOT_APP instead of going through pthread_getspecific().
//
// The slot is a process-wide resource shared with any other native code in the
// process, so only call this from a process Chrome owns, that is, not from a
// WebView host process. Call it once, as early as convenient; threads that
// already allocated pick the slot up lazily. No-op unless PartitionAlloc was
// built with `can_use_android_fast_tls`.
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void EnableAndroidFastTls();
#endif  // PA_BUILDFLAG(IS_ANDROID)

struct PA_COMPONENT_EXPORT(PARTITION_ALLOC) PartitionAllocator {
  PartitionAllocator();
  explicit PartitionAllocator(PartitionOptions opts) { init(opts); }
  ~PartitionAllocator();

  void init(PartitionOptions);

  PA_ALWAYS_INLINE PartitionRoot* root() { return &partition_root_; }
  PA_ALWAYS_INLINE const PartitionRoot* root() const {
    return &partition_root_;
  }

 private:
  PartitionRoot partition_root_;
};

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_PARTITION_ALLOC_H_
