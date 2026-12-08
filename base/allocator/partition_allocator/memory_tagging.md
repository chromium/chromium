# Memory Tagging in PartitionAlloc

This document describes how PartitionAlloc currently integrates hardware memory
tagging (Armv8.5-A Memory Tagging Extension, MTE, on 64-bit ARM platforms) and
the tagging API used inside the allocator.

For general PartitionAlloc architecture (SuperPages, normal buckets vs. direct
maps, `ThreadCache`, and out-of-line metadata), see
[PartitionAlloc.md](./PartitionAlloc.md) and [buckets.md](./buckets.md).

## Overview

Hardware memory tagging associates a short allocation tag with each aligned
memory granule (16 bytes on ARM64 MTE, `kMemTagGranuleSize`) and stores a
matching logical tag in the upper bits of pointers. On every memory access, the
hardware checks that the pointer tag matches the granule's allocation tag and
raises a fault on mismatch.

PartitionAlloc's current MTE integration is pragmatic and still evolving: it
aims for low overhead and type-safe tag handling inside the allocator, while
making explicit trade-offs in coverage (see [Current Limitations and
Trade-offs](#current-limitations-and-trade-offs) below).

## What Gets Tagged

### Normal Buckets vs. Direct Maps

* **Normal buckets up to `kMaxMemoryTaggingSize`**: Tagged at
  `kMemTagGranuleSize` granularity with one uniform tag per slot. On 64-bit
  platforms, PartitionAlloc's minimum slot alignment (`kAlignment = 16`)
  matches `kMemTagGranuleSize`, so adjacent slots never share a tag granule.
* **Larger normal buckets (`> kMaxMemoryTaggingSize`) and direct-mapped
  allocations**: Left untagged (tag `0`). Direct-mapped allocations already
  have guard pages at both ends, and retagging large ranges on every
  deallocation adds overhead.
* **Runtime gating**: Per-partition tagging is controlled by
  `PartitionRoot::ShouldTagSlotsOfSize(slot_size)` (checking the per-root
  `memory_tagging_enabled_` setting and `kMaxMemoryTaggingSize`). Low-level
  primitives in `tagging.h` where no `PartitionRoot` is in scope check a
  process-wide inline atomic (`internal::g_mte_enabled` via
  `internal::IsMemoryTaggingEnabled()`), so builds on hardware without MTE skip
  tagging instructions inline.

### Metadata vs. Data

* **Out-of-line metadata is untagged**: SuperPage metadata
  (`PartitionPageMetadata`, `SlotSpanMetadata`, out-of-line `BackupRefPtr`
  refcounts) lives in dedicated pages inside the SuperPage's leading guard
  region. Those pages are never tagged, and metadata lookups always strip
  pointer tags first.
* **In-slot metadata shares the slot's tag**: When `InSlotMetadata` is stored
  at the end of a slot, it is tagged with the same tag as the rest of the slot.
* **In-band freelist pointers carry tags**: Freed slots store an encoded
  `FreelistEntry` (`EncodedPoolOffset` / `PoolOffsetLookup` in
  `pool_offset_freelist.h` when pool-offset freelists are enabled) in the first
  word of the slot. On `Free()`, the slot is retagged *before* writing the
  freelist entry through the newly tagged pointer. `EncodedPoolOffset::Encode()`
  packs the pointer tag alongside the pool offset (using `SlotTagSpec`), and
  `Decode()` restores the tagged pointer on `Alloc()`.

## Tag Lifecycle

1. **Tag `0` is reserved for untagged memory**: Random tag selection always
   excludes tag `0` (`kPrctlTagAllowList = 0xfffe`, and `ChooseRandomTag()` /
   `AssignRandomTagToMemoryRange()` unconditionally OR bit `0` into the
   hardware exclusion mask), leaving 15 usable non-zero tags (`1..15`).
2. **Slot provisioning (`PartitionBucket::ProvisionMoreSlotsAndAllocOne`)**:
   When committing new slots in a `SlotSpan`, each tagged slot receives an
   independent random non-zero tag via `AssignRandomTagToMemoryRange()` (`IRG`
   + `STG`). The first slot is returned directly; the remaining provisioned
   slots are linked into the freelist with their newly assigned tags.
3. **Allocation (`Alloc` / `ThreadCache`)**: Popping a slot from the
   `ThreadCache` or `SlotSpan` freelist currently returns the tagged
   `SlotStart` as-is (reusing the tag assigned at provisioning or the previous
   `Free()`), without executing `LDG` or `STG` on the allocation fast path.
4. **Deallocation (`PartitionRoot::RetagSlotIfNeeded`)**:
   * **Probe-load before `STG`**: Because `STG` overwrites tag RAM without
     checking the caller's pointer tag, `RetagSlotIfNeeded()` performs a
     volatile 1-byte load through the caller's tagged pointer first so
     double-free or stale-tag frees fault immediately.
   * **Random retag excluding previous tag**: Extracts the caller's tag and
     calls `AssignRandomTagToMemoryRange(untagged_slot_start, slot_size,
     TagExclusionMask::Excluding(previous_tag))`.
   * **Quarantine interaction**: When `SchedulerLoopQuarantine` is enabled,
     retagging happens when a slot is released from quarantine
     (`ReleaseDequarantinedSlot()`), while quarantined memory remains zapped.
5. **No `LDG` on hot paths**: Neither `Alloc` nor `Free` paths execute `LDG`
   (`LoadTagFromMemory()`). `DCHECK` builds instrument `LoadTagFromMemory()`
   (`GetTagLoadCountForTesting()`) so unit tests catch accidental tag loads
   in allocation or deallocation paths.

## Current Limitations and Trade-offs

* **Probabilistic detection**: With 15 usable non-zero tags, general stale-tag
  and out-of-bounds detection is probabilistic (~14/15 per access).
  * **Temporal (UAF)**: Retagging on `Free()` excludes the slot's previous
    tag, so accesses to a freed slot before another retag cycle are caught, and
    stale-tag frees fault on the probe-load before `STG`. Subsequent reuses
    rely on random tag separation.
  * **Spatial (OOB)**: PartitionAlloc does not currently exclude neighboring
    slot tags (unlike parity or neighbor-`LDG` schemes), so a linear overflow
    into an adjacent slot is detected probabilistically (~14/15) rather than
    deterministically.
  * **Intra-slot overflows**: Because one uniform tag covers the entire slot,
    overflows into size-class slack or `InSlotMetadata` within the same slot
    are not detected.
* **Retag on free only**: Reusing the free-time tag on `Alloc()` keeps the
  allocation fast path free of tag stores, at the cost of not assigning a
  second distinct tag on allocation.
* **Size cutoff**: Only normal buckets up to `kMaxMemoryTaggingSize` are
  tagged.

## Tagging API

The tagging layer is split into three headers to keep widely included headers
lightweight and enforce tagged/untagged boundaries at compile time:

* **`untagged_addr.h`**: Pure register-level tag specifications and pointer
  helpers with no runtime or tag-RAM dependencies (safe to include from
  `raw_ptr` and `partition_address_space.h`):
  * `TagSpec<kShift, kBits, kStrip>`: Parameterizes tag bit position, width,
    and strip mask (`Extract`, `Strip`, `Attach`). Provides `MteTagSpec`
    (Arm64 bits `[59:56]`, stripping top byte `[63:56]`) and `NoTagSpec`.
  * `UntaggedAddr` (`BasicUntaggedAddr<ActiveTagSpec>`): Strongly typed
    untagged address wrapper with explicit `StripTag()` / `WithTag()` /
    `SplitTag()` conversions.
* **`slot_start.h`**: Standard-layout aggregate address wrappers (kept as
  aggregates so MSVC x64 and System V ABIs return them in registers without
  `sret` overhead):
  * `SlotStart`: Tagged slot address. Intentionally omits `.value()` and
    `uintptr_t` comparisons so tagged addresses cannot leak into untagged math.
  * `UntaggedSlotStart` and `SlotSpanStart`: Explicitly untagged slot and span
    addresses for metadata and offset calculations.
* **`tagging.h`**: Hardware tag-RAM primitives and runtime mode control:
  * `TagExclusionMask`: Strongly typed bitmask (`Empty()`, `Excluding(tag)`,
    `operator|`) where bit `t == 1` *excludes* tag `t`, avoiding polarity bugs
    with `kPrctlTagAllowList`.
  * `ChooseRandomTag(TagExclusionMask)`: Selects a random non-zero tag (`IRG`)
    without writing tag RAM.
  * `AssignTagToMemoryRange(UntaggedAddr, size, tag)` and
    `AssignRandomTagToMemoryRange(UntaggedAddr, size, TagExclusionMask)`:
    Writes tags across `[addr, addr + size)` (`STG`), enforcing granule
    alignment and non-zero size.
  * `LoadTagFromMemory(T*)`: Reads the allocation tag from tag RAM (`LDG`).
    Avoided on `Alloc()` and `Free()` hot paths, but used by callers that only
    hold an untagged address (such as `raw_ptr` BRP refcounting via
    `InSlotMetadataPointerLoadingTag`, `FreeAfterBRPQuarantine`, and
    `PurgeMemory` freelist straightening), as well as diagnostics and tests.
  * `ChangeMemoryTaggingModeForCurrentThread(TagViolationReportingMode)`:
    Switches between `kDisabled`, `kSynchronous`, and `kAsynchronous` reporting
    modes where supported by the OS.

### Testing Tag Hygiene on x86-64 (`PA_X86_DCHECK_POISON_TOP_BYTE`)

Because most CQ bots run on x86-64 without hardware memory tagging, x86-64
`DCHECK` builds (without sanitizers) populate bits `[59:56]` of `SlotStart` and
`EncodedPoolOffset` (`PoolOffsetLookup`) with a constant poison nibble
(`kX86DcheckPoisonTag = 0x0a`) and strip it only when materializing a canonical
pointer. Any code that accidentally uses a tagged `SlotStart` or pool offset as
a raw address without stripping the tag faults immediately on x86-64 bots.
