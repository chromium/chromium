// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/trace_event/malloc_dump_provider.h"

#include <stddef.h>

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/allocator/buildflags.h"
#include "base/strings/strcat.h"
#include "base/trace_event/malloc_dump_provider_internal.h"
#include "base/trace_event/memory_dump_manager.h"
#include "base/trace_event/process_memory_dump.h"
#include "build/build_config.h"
#include "partition_alloc/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
#include "base/byte_size.h"
#include "base/memory/sanitized_object.h"
#include "partition_alloc/partition_root.h"
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

// The configurations in which MallocDumpProvider reports mallinfo(3) stats; see
// malloc_dump_provider_mallinfo.cc.
#if (PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && BUILDFLAG(IS_ANDROID)) || \
    (!PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && !BUILDFLAG(IS_WIN) &&    \
     !BUILDFLAG(IS_APPLE) && !BUILDFLAG(IS_FUCHSIA))
#define MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO
#endif

namespace base::trace_event {

#if BUILDFLAG(IS_WIN) || PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    defined(MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO)

namespace {

const MemoryAllocatorDump* FindAllocatorDump(const ProcessMemoryDump& pmd,
                                             std::string_view name) {
  auto it = pmd.allocator_dumps().find(std::string(name));
  return it == pmd.allocator_dumps().cend() ? nullptr : it->second.get();
}

std::optional<uint64_t> GetScalarEntry(const MemoryAllocatorDump& dump,
                                       std::string_view name,
                                       std::string_view units) {
  for (const auto& entry : dump.entries()) {
    if (entry.name == name) {
      CHECK_EQ(MemoryAllocatorDump::Entry::EntryType::kUint64,
               entry.entry_type);
      CHECK_EQ(units, entry.units);
      return entry.value_uint64;
    }
  }
  return std::nullopt;
}

std::optional<uint64_t> GetBytesEntry(const MemoryAllocatorDump& dump,
                                      std::string_view name) {
  return GetScalarEntry(dump, name, MemoryAllocatorDump::kUnitsBytes);
}

#if BUILDFLAG(IS_WIN) || defined(MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO)
// The name AddSuballocation() gives the child it creates under `parent_name`.
std::string SuballocationDumpName(std::string_view parent_name,
                                  const MemoryAllocatorDump& owner) {
  return std::string(parent_name) + "/__" + owner.guid().ToString();
}
#endif

// The kSuballocationTarget expected in this build.
const char* PrimaryBackendObjectsDumpName() {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  return MallocDumpProvider::kPartitionsAllocatedObjects;
#elif defined(MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO)
  return MallocDumpProvider::kSysMallocAllocatedObjects;
#else
  return MallocDumpProvider::kAllocatedObjects;
#endif
}

}  // namespace

TEST(MallocDumpProviderTest, SuballocationTargetIsTheSystemAllocatorPool) {
  EXPECT_STREQ(MallocDumpProvider::kSuballocationTarget,
               PrimaryBackendObjectsDumpName());
#if defined(MALLOC_MEMORY_TRACING_SUPPORTED)
  EXPECT_STREQ(MemoryDumpManager::GetInstance()->system_allocator_pool_name(),
               MallocDumpProvider::kSuballocationTarget);
#else
  // MallocDumpProvider is not registered, so there is no pool to suballocate
  // from.
  EXPECT_EQ(MemoryDumpManager::GetInstance()->system_allocator_pool_name(),
            nullptr);
#endif
}

// The target must exist at every level of detail suballocations are made at.
TEST(MallocDumpProviderTest, SuballocationTargetIsReported) {
  for (MemoryDumpLevelOfDetail level_of_detail :
       {MemoryDumpLevelOfDetail::kBackground, MemoryDumpLevelOfDetail::kLight,
        MemoryDumpLevelOfDetail::kDetailed}) {
    std::unique_ptr<MallocDumpProvider> mdp =
        MallocDumpProvider::CreateForTesting();
    const MemoryDumpArgs dump_args = {level_of_detail};
    ProcessMemoryDump pmd(dump_args);
    ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

    EXPECT_TRUE(
        FindAllocatorDump(pmd, MallocDumpProvider::kSuballocationTarget))
        << MallocDumpProvider::kSuballocationTarget << " was not reported at "
        << static_cast<int>(level_of_detail);
  }
}

// Any other child of the target would be summed with the stubs.
TEST(MallocDumpProviderTest, SuballocationTargetHasNoChildrenOfItsOwn) {
  for (MemoryDumpLevelOfDetail level_of_detail :
       {MemoryDumpLevelOfDetail::kBackground, MemoryDumpLevelOfDetail::kLight,
        MemoryDumpLevelOfDetail::kDetailed}) {
    std::unique_ptr<MallocDumpProvider> mdp =
        MallocDumpProvider::CreateForTesting();
    const MemoryDumpArgs dump_args = {level_of_detail};
    ProcessMemoryDump pmd(dump_args);
    ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

    const std::string target_prefix =
        std::string(MallocDumpProvider::kSuballocationTarget) + "/";
    for (const auto& [name, dump] : pmd.allocator_dumps()) {
      EXPECT_FALSE(name.starts_with(target_prefix))
          << name << " was reported at " << static_cast<int>(level_of_detail);
    }
  }
}

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    defined(MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO)
// The backend's objects dump already keeps the stubs out of the malloc total;
// an edge from the pool as well would subtract the objects twice.
TEST(MallocDumpProviderTest, AllocatedObjectsPoolOwnsNothing) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kDetailed};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  const MemoryAllocatorDump* allocated_objects_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kAllocatedObjects);
  ASSERT_TRUE(allocated_objects_dump);

  const auto& edges = pmd.allocator_dumps_edges();
  EXPECT_TRUE(edges.find(allocated_objects_dump->guid()) == edges.cend());
}
#endif

// No stubs to neutralize there, and each backend's objects dump owns it
// already.
TEST(MallocDumpProviderTest, AllocatedObjectsPoolOwnsNothingInBackgroundDumps) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kBackground};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  const MemoryAllocatorDump* allocated_objects_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kAllocatedObjects);
  ASSERT_TRUE(allocated_objects_dump);

  const auto& edges = pmd.allocator_dumps_edges();
  EXPECT_TRUE(edges.find(allocated_objects_dump->guid()) == edges.cend());
}

#endif  // BUILDFLAG(IS_WIN) || PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) ||
        // defined(MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO)

#if BUILDFLAG(IS_WIN)

namespace {

class ScopedTestHeap {
 public:
  ScopedTestHeap() : handle_(::HeapCreate(0, 0, 0)) { CHECK(handle_); }
  ~ScopedTestHeap() { CHECK(::HeapDestroy(handle_)); }

  ScopedTestHeap(const ScopedTestHeap&) = delete;
  ScopedTestHeap& operator=(const ScopedTestHeap&) = delete;

  HANDLE handle() { return handle_; }

 private:
  HANDLE handle_;
};

// Above the historical HeapAlloc->VirtualAlloc threshold (~512 KB), so the
// allocation is guaranteed to appear as an orphan busy entry.
constexpr size_t kLargeAllocBytes = 2 * 1024 * 1024;

}  // namespace

TEST(MallocDumpProviderTest, WinHeapInfo_EmptyHeap) {
  ScopedTestHeap heap;

  auto info = internal::WinHeapInfo::FromHandleForTesting(heap.handle());

  EXPECT_EQ(info.allocated_size, 0u);
  EXPECT_EQ(info.block_count, 0u);
  // A fresh heap has at least one reserved region.
  EXPECT_GT(info.committed_size + info.uncommitted_size, 0u);
}

TEST(MallocDumpProviderTest, WinHeapInfo_SmallAllocStaysInRegion) {
  ScopedTestHeap heap;
  void* p = ::HeapAlloc(heap.handle(), 0, 64);
  ASSERT_TRUE(p);

  auto info = internal::WinHeapInfo::FromHandleForTesting(heap.handle());

  EXPECT_GE(info.allocated_size, 64u);
  EXPECT_GE(info.block_count, 1u);
  // The block lives inside a region whose committed bytes already include it,
  // so committed_size must dominate allocated_size.
  EXPECT_GE(info.committed_size, info.allocated_size);

  ::HeapFree(heap.handle(), 0, p);
}

TEST(MallocDumpProviderTest, WinHeapInfo_LargeAllocBecomesOrphanBusy) {
  ScopedTestHeap heap;
  void* p = ::HeapAlloc(heap.handle(), 0, kLargeAllocBytes);
  ASSERT_TRUE(p);

  auto info = internal::WinHeapInfo::FromHandleForTesting(heap.handle());

  EXPECT_GE(info.allocated_size, kLargeAllocBytes);
  EXPECT_GE(info.block_count, 1u);
  // Regression assertion for the orphan-busy-entry fix: committed_size must
  // grow with the large allocation. Before the fix, large blocks lived
  // outside any PROCESS_HEAP_REGION and were not counted as committed, so
  // committed_size would have been (much) less than allocated_size.
  EXPECT_GE(info.committed_size, info.allocated_size);

  ::HeapFree(heap.handle(), 0, p);
}

#endif  // BUILDFLAG(IS_WIN)

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

// malloc/partitions reports the resident footprint of PartitionAlloc. The
// objects allocated out of it are reported by
// malloc/allocated_objects/partitions.
TEST(MallocDumpProviderTest, PartitionsDumpReportsFootprint) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kDetailed};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  const MemoryAllocatorDump* partitions_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kPartitions);
  ASSERT_TRUE(partitions_dump);

  std::optional<uint64_t> size =
      GetBytesEntry(*partitions_dump, MemoryAllocatorDump::kNameSize);
  std::optional<uint64_t> virtual_size =
      GetBytesEntry(*partitions_dump, "virtual_size");
  std::optional<uint64_t> allocated_objects_size =
      GetBytesEntry(*partitions_dump, "allocated_objects_size");
  std::optional<uint64_t> committed_size =
      GetBytesEntry(*partitions_dump, "virtual_committed_size");
  std::optional<uint64_t> wasted = GetBytesEntry(*partitions_dump, "wasted");
  std::optional<uint64_t> fragmentation =
      GetScalarEntry(*partitions_dump, "fragmentation", "percent");
  ASSERT_TRUE(size.has_value());
  ASSERT_TRUE(virtual_size.has_value());
  ASSERT_TRUE(allocated_objects_size.has_value());
  ASSERT_TRUE(committed_size.has_value());
  ASSERT_TRUE(wasted.has_value());
  ASSERT_TRUE(fragmentation.has_value());

  // virtual_size is address space, which cannot be smaller than the resident
  // bytes mapped into it.
  EXPECT_GE(*virtual_size, *size);
  EXPECT_LE(*wasted, *committed_size);
  EXPECT_LE(*fragmentation, 100u);

  // wasted and fragmentation have the same meaning as in each partition's own
  // dump, so the totals are the sum of the partitions' values.
  const std::string partition_prefix =
      std::string(MallocDumpProvider::kPartitions) + "/";
  uint64_t partitions_committed_size = 0;
  uint64_t partitions_wasted = 0;
  for (const auto& [name, dump] : pmd.allocator_dumps()) {
    if (!name.starts_with(partition_prefix) ||
        name.find('/', partition_prefix.size()) != std::string::npos) {
      continue;
    }
    std::optional<uint64_t> partition_committed_size =
        GetBytesEntry(*dump, "virtual_committed_size");
    std::optional<uint64_t> partition_wasted = GetBytesEntry(*dump, "wasted");
    ASSERT_TRUE(partition_committed_size.has_value()) << name;
    ASSERT_TRUE(partition_wasted.has_value()) << name;
    partitions_committed_size += *partition_committed_size;
    partitions_wasted += *partition_wasted;
  }
  EXPECT_EQ(*committed_size, partitions_committed_size);
  EXPECT_EQ(*wasted, partitions_wasted);
  EXPECT_EQ(*fragmentation,
            *committed_size == 0 ? 0 : 100 * *wasted / *committed_size);
}

// The PartitionAlloc objects dump carries the total the partitions dump
// reports.
TEST(MallocDumpProviderTest, PartitionsObjectsCarryTheReportedTotal) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kDetailed};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  const MemoryAllocatorDump* partitions_objects_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kPartitionsAllocatedObjects);
  const MemoryAllocatorDump* partitions_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kPartitions);
  ASSERT_TRUE(partitions_objects_dump);
  ASSERT_TRUE(partitions_dump);

  EXPECT_EQ(
      GetBytesEntry(*partitions_objects_dump, MemoryAllocatorDump::kNameSize),
      GetBytesEntry(*partitions_dump, "allocated_objects_size"));

  // Like the other backends' objects dumps, it also counts the objects: the
  // sum of the partitions' counts.
  const std::string partition_prefix =
      std::string(MallocDumpProvider::kPartitions) + "/";
  uint64_t partitions_objects_count = 0;
  for (const auto& [name, dump] : pmd.allocator_dumps()) {
    if (!name.starts_with(partition_prefix) ||
        name.find('/', partition_prefix.size()) != std::string::npos) {
      continue;
    }
    std::optional<uint64_t> partition_objects_count =
        GetScalarEntry(*dump, "allocated_objects_count", "count");
    ASSERT_TRUE(partition_objects_count.has_value()) << name;
    partitions_objects_count += *partition_objects_count;
  }
  EXPECT_EQ(GetScalarEntry(*partitions_objects_dump,
                           MemoryAllocatorDump::kNameObjectCount,
                           MemoryAllocatorDump::kUnitsObjects),
            partitions_objects_count);
}

// Otherwise the objects would be counted twice under malloc.
TEST(MallocDumpProviderTest, PartitionsObjectsOwnPartitions) {
  for (MemoryDumpLevelOfDetail level_of_detail :
       {MemoryDumpLevelOfDetail::kBackground, MemoryDumpLevelOfDetail::kLight,
        MemoryDumpLevelOfDetail::kDetailed}) {
    std::unique_ptr<MallocDumpProvider> mdp =
        MallocDumpProvider::CreateForTesting();
    const MemoryDumpArgs dump_args = {level_of_detail};
    ProcessMemoryDump pmd(dump_args);
    ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

    const MemoryAllocatorDump* partitions_dump =
        FindAllocatorDump(pmd, MallocDumpProvider::kPartitions);
    const MemoryAllocatorDump* partitions_objects_dump =
        FindAllocatorDump(pmd, MallocDumpProvider::kPartitionsAllocatedObjects);
    ASSERT_TRUE(partitions_dump);
    ASSERT_TRUE(partitions_objects_dump);

    const auto& edges = pmd.allocator_dumps_edges();
    auto edge = edges.find(partitions_objects_dump->guid());
    ASSERT_TRUE(edge != edges.cend());
    EXPECT_EQ(edge->second.target.ToUint64(),
              partitions_dump->guid().ToUint64());
  }
}

// The cached slots are already in the partition's buckets, so the thread cache
// dump keeps its size but owns the buckets, to not count them twice.
TEST(MallocDumpProviderTest, ThreadCacheDumpsOwnTheirBuckets) {
  for (MemoryDumpLevelOfDetail level_of_detail :
       {MemoryDumpLevelOfDetail::kBackground, MemoryDumpLevelOfDetail::kLight,
        MemoryDumpLevelOfDetail::kDetailed}) {
    std::unique_ptr<MallocDumpProvider> mdp =
        MallocDumpProvider::CreateForTesting();
    const MemoryDumpArgs dump_args = {level_of_detail};
    ProcessMemoryDump pmd(dump_args);
    ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

    constexpr std::string_view kSuffix = "/thread_cache";
    size_t thread_cache_dumps = 0;
    const auto& edges = pmd.allocator_dumps_edges();
    for (const auto& [name, dump] : pmd.allocator_dumps()) {
      if (!name.ends_with(kSuffix)) {
        continue;
      }
      ++thread_cache_dumps;
      EXPECT_TRUE(GetBytesEntry(*dump, MemoryAllocatorDump::kNameSize)) << name;

      auto edge = edges.find(dump->guid());
      // Background dumps have no buckets to double count.
      if (level_of_detail == MemoryDumpLevelOfDetail::kBackground) {
        EXPECT_TRUE(edge == edges.cend()) << name;
        continue;
      }
      const MemoryAllocatorDump* buckets_dump = FindAllocatorDump(
          pmd, base::StrCat({std::string_view(name).substr(
                                 0, name.size() - kSuffix.size()),
                             "/buckets"}));
      ASSERT_TRUE(buckets_dump) << name;
      ASSERT_TRUE(edge != edges.cend()) << name;
      EXPECT_EQ(edge->second.target.ToUint64(), buckets_dump->guid().ToUint64())
          << name;
    }
    EXPECT_GT(thread_cache_dumps, 0u);
  }
}

#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

#if BUILDFLAG(IS_WIN)

namespace {

constexpr char kWinHeapWasteDumpName[] =
    "malloc/win_heap/metadata_fragmentation_caches";
constexpr char kMallocWasteDumpName[] = "malloc/metadata_fragmentation_caches";

// The dump reporting the objects allocated out of the WinHeap: its own with
// PartitionAlloc-as-malloc, otherwise the pool, which only holds those.
const char* WinHeapObjectsDumpName() {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  return MallocDumpProvider::kWinHeapAllocatedObjects;
#else
  return MallocDumpProvider::kAllocatedObjects;
#endif
}

}  // namespace

// malloc/win_heap reports the resident footprint of the heap. The objects
// allocated out of it are reported by WinHeapObjectsDumpName().
TEST(MallocDumpProviderTest, WinHeapDumpReportsFootprint) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kDetailed};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  const MemoryAllocatorDump* win_heap_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kWinHeap);
  const MemoryAllocatorDump* win_heap_objects_dump =
      FindAllocatorDump(pmd, WinHeapObjectsDumpName());
  ASSERT_TRUE(win_heap_dump);
  ASSERT_TRUE(win_heap_objects_dump);

  std::optional<uint64_t> size =
      GetBytesEntry(*win_heap_dump, MemoryAllocatorDump::kNameSize);
  std::optional<uint64_t> committed_size =
      GetBytesEntry(*win_heap_dump, "virtual_committed_size");
  std::optional<uint64_t> virtual_size =
      GetBytesEntry(*win_heap_dump, "virtual_size");
  std::optional<uint64_t> allocated_size =
      GetBytesEntry(*win_heap_objects_dump, MemoryAllocatorDump::kNameSize);
  std::optional<uint64_t> wasted = GetBytesEntry(*win_heap_dump, "wasted");
  std::optional<uint64_t> fragmentation =
      GetScalarEntry(*win_heap_dump, "fragmentation", "percent");
  ASSERT_TRUE(size.has_value());
  ASSERT_TRUE(committed_size.has_value());
  ASSERT_TRUE(virtual_size.has_value());
  ASSERT_TRUE(allocated_size.has_value());
  ASSERT_TRUE(wasted.has_value());
  ASSERT_TRUE(fragmentation.has_value());

  // Resident size is approximated with the committed heap size.
  EXPECT_EQ(*size, *committed_size);
  // virtual_size is committed + uncommitted, and the committed bytes of a
  // region already include the blocks allocated inside it.
  EXPECT_GE(*virtual_size, *committed_size);
  EXPECT_GE(*committed_size, *allocated_size);
  EXPECT_EQ(GetBytesEntry(*win_heap_dump, "allocated_objects_size"),
            allocated_size);
  // The committed bytes are either handed out to a live allocation or wasted.
  EXPECT_EQ(*committed_size, *allocated_size + *wasted);
  EXPECT_LE(*fragmentation, 100u);
}

// The wasted bytes are reported under malloc/win_heap so that its children
// account for the whole committed heap, and are excluded from the malloc-wide
// malloc/metadata_fragmentation_caches to avoid counting them twice.
TEST(MallocDumpProviderTest, WinHeapWasteReportedUnderHeapDump) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kDetailed};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  const MemoryAllocatorDump* win_heap_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kWinHeap);
  ASSERT_TRUE(win_heap_dump);
  std::optional<uint64_t> wasted = GetBytesEntry(*win_heap_dump, "wasted");
  ASSERT_TRUE(wasted.has_value());

  // Every backend on Windows reports its own waste, so nothing is left for the
  // malloc-wide waste dump.
  EXPECT_FALSE(FindAllocatorDump(pmd, kMallocWasteDumpName));

  const MemoryAllocatorDump* waste_dump =
      FindAllocatorDump(pmd, kWinHeapWasteDumpName);
  if (*wasted == 0) {
    // A heap whose committed bytes are all handed out gets no waste dump.
    EXPECT_FALSE(waste_dump);
    return;
  }
  ASSERT_TRUE(waste_dump);
  EXPECT_EQ(GetBytesEntry(*waste_dump, MemoryAllocatorDump::kNameSize), wasted);
}

// The objects allocated out of the WinHeap are accounted for under the system
// allocator pool, and reported as suballocated from malloc/win_heap so that the
// heap dump does not account for them a second time.
TEST(MallocDumpProviderTest, WinHeapAllocatedObjectsAreSuballocatedFromHeap) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kDetailed};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  const MemoryAllocatorDump* win_heap_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kWinHeap);
  const MemoryAllocatorDump* win_heap_objects_dump =
      FindAllocatorDump(pmd, WinHeapObjectsDumpName());
  ASSERT_TRUE(win_heap_dump);
  ASSERT_TRUE(win_heap_objects_dump);
  EXPECT_TRUE(
      GetBytesEntry(*win_heap_objects_dump, MemoryAllocatorDump::kNameSize)
          .has_value());
  EXPECT_TRUE(GetScalarEntry(*win_heap_objects_dump,
                             MemoryAllocatorDump::kNameObjectCount,
                             MemoryAllocatorDump::kUnitsObjects)
                  .has_value());

  // AddSuballocation() names the child after the owner's guid and leaves it
  // without a size of its own: the UI groups nodes named this way under a
  // synthetic "suballocations" entry of the parent, and takes their size from
  // the owner.
  const MemoryAllocatorDump* suballocation_dump =
      FindAllocatorDump(pmd, SuballocationDumpName(MallocDumpProvider::kWinHeap,
                                                   *win_heap_objects_dump));
  ASSERT_TRUE(suballocation_dump);
  EXPECT_FALSE(
      GetBytesEntry(*suballocation_dump, MemoryAllocatorDump::kNameSize)
          .has_value());

  const auto& edges = pmd.allocator_dumps_edges();
  auto edge = edges.find(win_heap_objects_dump->guid());
  ASSERT_TRUE(edge != edges.cend());
  EXPECT_EQ(edge->second.target.ToUint64(),
            suballocation_dump->guid().ToUint64());

  // An owner of the heap dump itself would find the objects already owned
  // through the suballocation, and would take its share out of the waste.
  for (const auto& [source, owning_edge] : edges) {
    EXPECT_NE(owning_edge.target.ToUint64(), win_heap_dump->guid().ToUint64());
  }
}

// Walking the heap is too expensive for the lighter levels of detail, so no
// dumps are created for them at all.
TEST(MallocDumpProviderTest, WinHeapDumpsOmittedBelowDetailedLevel) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kBackground};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  EXPECT_FALSE(FindAllocatorDump(pmd, MallocDumpProvider::kWinHeap));
  EXPECT_FALSE(
      FindAllocatorDump(pmd, MallocDumpProvider::kWinHeapAllocatedObjects));
  EXPECT_FALSE(FindAllocatorDump(pmd, kWinHeapWasteDumpName));
}

#endif  // BUILDFLAG(IS_WIN)

#if defined(MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO)

namespace {

constexpr char kSysMallocWasteDumpName[] =
    "malloc/sys_malloc/metadata_fragmentation_caches";

}  // namespace

// malloc/sys_malloc reports what the allocator holds as address space only, as
// the held bytes include released pages, and its live objects are suballocated
// from it.
TEST(MallocDumpProviderTest, SysMallocDumpReportsHeldMemoryAsVirtual) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kDetailed};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  const MemoryAllocatorDump* sys_malloc_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kSysMalloc);
  const MemoryAllocatorDump* sys_malloc_objects_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kSysMallocAllocatedObjects);
  ASSERT_TRUE(sys_malloc_dump);
  ASSERT_TRUE(sys_malloc_objects_dump);

  std::optional<uint64_t> size =
      GetBytesEntry(*sys_malloc_dump, MemoryAllocatorDump::kNameSize);
  std::optional<uint64_t> committed_size =
      GetBytesEntry(*sys_malloc_dump, "virtual_committed_size");
  std::optional<uint64_t> allocated_objects_size =
      GetBytesEntry(*sys_malloc_dump, "allocated_objects_size");
  std::optional<uint64_t> wasted = GetBytesEntry(*sys_malloc_dump, "wasted");
  std::optional<uint64_t> fragmentation =
      GetScalarEntry(*sys_malloc_dump, "fragmentation", "percent");
  ASSERT_TRUE(size.has_value());
  ASSERT_TRUE(committed_size.has_value());
  ASSERT_TRUE(allocated_objects_size.has_value());
  ASSERT_TRUE(wasted.has_value());
  ASSERT_TRUE(fragmentation.has_value());

  // mallinfo(3) reports the held memory as arena + hblkhd, which is what the
  // committed bytes and the address space are derived from. The footprint is
  // only the live objects.
  EXPECT_EQ(GetBytesEntry(*sys_malloc_dump, "virtual_size"), committed_size);
  EXPECT_EQ(*size, *allocated_objects_size);
  // The committed bytes are either handed out to a live allocation or wasted.
  EXPECT_EQ(*committed_size, *allocated_objects_size + *wasted);
  EXPECT_LE(*fragmentation, 100u);
  EXPECT_EQ(*fragmentation,
            *committed_size == 0 ? 0 : 100 * *wasted / *committed_size);
  EXPECT_EQ(
      GetBytesEntry(*sys_malloc_objects_dump, MemoryAllocatorDump::kNameSize),
      allocated_objects_size);

  const MemoryAllocatorDump* suballocation_dump = FindAllocatorDump(
      pmd, SuballocationDumpName(MallocDumpProvider::kSysMalloc,
                                 *sys_malloc_objects_dump));
  ASSERT_TRUE(suballocation_dump);
  const auto& edges = pmd.allocator_dumps_edges();
  auto edge = edges.find(sys_malloc_objects_dump->guid());
  ASSERT_TRUE(edge != edges.cend());
  EXPECT_EQ(edge->second.target.ToUint64(),
            suballocation_dump->guid().ToUint64());
}

// The waste is not resident, so it is only reported as a scalar, never as a
// dump that would add to the footprint.
TEST(MallocDumpProviderTest, SysMallocWasteNotReportedAsSysMallocDump) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kDetailed};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  ASSERT_TRUE(FindAllocatorDump(pmd, MallocDumpProvider::kSysMalloc));
  EXPECT_FALSE(FindAllocatorDump(pmd, kSysMallocWasteDumpName));
}

// Unlike the WinHeap dumps, these are reported at every level of detail, so
// they have to be in the background mode allowlist. A name missing from it is
// routed to the black hole dump instead, which DCHECKs.
TEST(MallocDumpProviderTest, SysMallocDumpsReportedInBackgroundDumps) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kBackground};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  EXPECT_TRUE(FindAllocatorDump(pmd, MallocDumpProvider::kSysMalloc));
  EXPECT_TRUE(
      FindAllocatorDump(pmd, MallocDumpProvider::kSysMallocAllocatedObjects));
}

// AddSuballocation() creates no dumps in background mode, so without an edge
// of its own malloc/allocated_objects/sys_malloc and malloc/sys_malloc would
// both be counted in full under malloc, inflating the malloc-wide total by the
// size of the live objects.
TEST(MallocDumpProviderTest, SysMallocObjectsOwnSysMallocInBackgroundDumps) {
  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kBackground};
  ProcessMemoryDump pmd(dump_args);
  ASSERT_TRUE(mdp->OnMemoryDump(dump_args, &pmd));

  const MemoryAllocatorDump* sys_malloc_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kSysMalloc);
  const MemoryAllocatorDump* sys_malloc_objects_dump =
      FindAllocatorDump(pmd, MallocDumpProvider::kSysMallocAllocatedObjects);
  ASSERT_TRUE(sys_malloc_dump);
  ASSERT_TRUE(sys_malloc_objects_dump);

  const auto& edges = pmd.allocator_dumps_edges();
  auto edge = edges.find(sys_malloc_objects_dump->guid());
  ASSERT_TRUE(edge != edges.cend());
  EXPECT_EQ(edge->second.target.ToUint64(), sys_malloc_dump->guid().ToUint64());
}

#endif  // defined(MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO)

#if defined(MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)

// mallinfo2() fields are size_t, so values above 2 GiB are valid.
TEST(MallocDumpProviderTest, MallinfoTotalsFromSizeTKeepValuesAbove2GiB) {
  constexpr size_t kGigabyte = size_t{1} << 30;
  const internal::MallinfoTotals totals = internal::MallinfoTotalsFromSizeT(
      /*arena=*/kGigabyte, /*hblkhd=*/kGigabyte + 4096,
      /*uordblks=*/kGigabyte);

  EXPECT_EQ(totals.held_size, 2 * kGigabyte + 4096);
  EXPECT_EQ(totals.allocated_size, kGigabyte);
}

#endif  // defined(MALLOC_DUMP_PROVIDER_REPORTS_MALLINFO) ||
        // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

// Adding two int fields must not overflow int.
TEST(MallocDumpProviderTest, MallinfoTotalsFromIntWidenBeforeAdding) {
  constexpr int kIntMax = std::numeric_limits<int>::max();
  const internal::MallinfoTotals totals = internal::MallinfoTotalsFromInt(
      /*arena=*/kIntMax, /*hblkhd=*/kIntMax, /*uordblks=*/kIntMax);

  EXPECT_EQ(totals.held_size, 2 * size_t{kIntMax});
  EXPECT_EQ(totals.allocated_size, size_t{kIntMax});
}

// glibc truncates a 3 GiB counter to a negative int; it reads back as 3 GiB.
TEST(MallocDumpProviderTest,
     MallinfoTotalsFromIntReadNegativeFieldsAsUnsigned) {
  constexpr size_t k3GiB = size_t{3} << 30;
  constexpr int kTruncated3GiB = static_cast<int>(uint32_t{3} << 30);
  static_assert(kTruncated3GiB < 0);

  internal::MallinfoTotals totals = internal::MallinfoTotalsFromInt(
      /*arena=*/kTruncated3GiB, /*hblkhd=*/4096, /*uordblks=*/2048);
  EXPECT_EQ(totals.held_size, k3GiB + 4096);
  EXPECT_EQ(totals.allocated_size, 2048u);

  totals = internal::MallinfoTotalsFromInt(
      /*arena=*/4096, /*hblkhd=*/kTruncated3GiB, /*uordblks=*/2048);
  EXPECT_EQ(totals.held_size, k3GiB + 4096);
  EXPECT_EQ(totals.allocated_size, 2048u);

  totals = internal::MallinfoTotalsFromInt(
      /*arena=*/4096, /*hblkhd=*/4096, /*uordblks=*/kTruncated3GiB);
  EXPECT_EQ(totals.held_size, 8192u);
  EXPECT_EQ(totals.allocated_size, k3GiB);
}

#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

namespace {

class NormalTestClass1 {
 public:
  NormalTestClass1() = default;

  uint8_t unused_padding[15];
};

class LeakedTestClass1 {
  LEAKED_SANITIZED_OBJECT();

 public:
  LeakedTestClass1() = default;

  uint8_t unused_padding[15];
};

class LeakedTestClass2 {
  LEAKED_SANITIZED_OBJECT();

 public:
  LeakedTestClass2() = default;

  uint8_t unused_padding[2047];
};

std::pair<bool, size_t> GetIntendedLeakSize() {
  constexpr std::string_view kIntendedLeakSize = "intended_leak_size";
  constexpr std::string_view kAllocatorDumpName = "malloc/partitions/leaked";

  std::unique_ptr<MallocDumpProvider> mdp =
      MallocDumpProvider::CreateForTesting();
  const MemoryDumpArgs dump_args = {MemoryDumpLevelOfDetail::kBackground};
  ProcessMemoryDump pmd(dump_args);
  mdp->OnMemoryDump(dump_args, &pmd);

  auto iterator = pmd.allocator_dumps().find(std::string(kAllocatorDumpName));
  if (pmd.allocator_dumps().cend() == iterator) {
    return std::make_pair(false, 0u);
  }
  for (const auto& entry : iterator->second->entries()) {
    if (entry.name == kIntendedLeakSize) {
      CHECK_EQ(MemoryAllocatorDump::Entry::EntryType::kUint64,
               entry.entry_type);
      CHECK_EQ(MemoryAllocatorDump::kUnitsBytes, entry.units);
      return std::make_pair(true, entry.value_uint64);
    }
  }
  return std::make_pair(false, 0u);
}

}  // namespace

TEST(MallocDumpProviderTest, AllocatedObjectsSizeIncludesLeakedObjectRoot) {
  auto* root = base::internal::LeakedSecurityObjectAllocator();
  const size_t before =
      MallocDumpProvider::GetPartitionAllocAllocatedObjectsSize();
  constexpr size_t kAllocationSize = base::MiB(8).InBytes();
  void* allocation = root->Alloc(kAllocationSize);
  const size_t after =
      MallocDumpProvider::GetPartitionAllocAllocatedObjectsSize();
  root->Free(allocation);
  EXPECT_GE(after, before + kAllocationSize);
}

TEST(MallocDumpProviderTest, DumpIntendedLeakedSize) {
  // To avoid flakiness, firstly we will measure current `intended_leak_size`.
  // The flakiness will be caused by `safety_checks_unittests` because the tests
  // leak some objects at free().
  size_t expected_intended_leak_size;
  expected_intended_leak_size = GetIntendedLeakSize().second;

  const auto* leaked_security_object_root =
      base::internal::LeakedSecurityObjectAllocator();
  ASSERT_NE(leaked_security_object_root, nullptr);

  // Allocate and deallocate normal object. This doesn't cause any memory leaks.
  {
    std::unique_ptr<NormalTestClass1> normal_obj1 =
        std::make_unique<NormalTestClass1>();
    ASSERT_NE(normal_obj1, nullptr);
    EXPECT_NE(
        leaked_security_object_root,
        partition_alloc::PartitionRoot::GetRootFromAddress(normal_obj1.get()));
  }
  {
    auto intended_leak_size = GetIntendedLeakSize();
    EXPECT_TRUE(intended_leak_size.first);
    EXPECT_EQ(expected_intended_leak_size, intended_leak_size.second);
  }

  // Allocate and deallocate leaked security object. This will cause memory
  // leak.
  {
    std::unique_ptr<LeakedTestClass1> leaked_obj1 =
        std::make_unique<LeakedTestClass1>();
    ASSERT_NE(leaked_obj1, nullptr);
    EXPECT_EQ(
        leaked_security_object_root,
        partition_alloc::PartitionRoot::GetRootFromAddress(leaked_obj1.get()));
    // `intended_leaked_size` is calculated based on `slot_size`.
    expected_intended_leak_size +=
        leaked_security_object_root->GetSlotSizeForTesting(leaked_obj1.get());
  }

  {
    auto intended_leak_size = GetIntendedLeakSize();
    EXPECT_TRUE(intended_leak_size.first);
    EXPECT_EQ(expected_intended_leak_size, intended_leak_size.second);
  }

  {
    std::unique_ptr<LeakedTestClass2> leaked_obj2 =
        std::make_unique<LeakedTestClass2>();
    ASSERT_NE(leaked_obj2, nullptr);
    EXPECT_EQ(
        leaked_security_object_root,
        partition_alloc::PartitionRoot::GetRootFromAddress(leaked_obj2.get()));
    expected_intended_leak_size +=
        leaked_security_object_root->GetSlotSizeForTesting(leaked_obj2.get());
  }

  {
    auto intended_leak_size = GetIntendedLeakSize();
    EXPECT_TRUE(intended_leak_size.first);
    EXPECT_EQ(expected_intended_leak_size, intended_leak_size.second);
  }
}

#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

}  // namespace base::trace_event
