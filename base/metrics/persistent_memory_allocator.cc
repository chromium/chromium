// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/persistent_memory_allocator.h"

#include <assert.h>

#include <algorithm>
#include <atomic>
#include <optional>
#include <string_view>

#include "base/bits.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/debug/alias.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/files/memory_mapped_file.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/persistent_histogram_allocator.h"
#include "base/metrics/sparse_histogram.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/system/sys_info.h"
#include "base/threading/scoped_blocking_call.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/features.h"
#include "base/win/winbase_shim.h"
#elif BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
#include <sys/mman.h>
#if BUILDFLAG(IS_ANDROID)
#include <sys/prctl.h>
#endif
#endif

#define PMA "PMA-DBG"

namespace {

// Limit of memory segment size. It has to fit in an unsigned 32-bit number and
// should be a power of 2 in order to accommodate almost any page size.
constexpr uint32_t kSegmentMaxSize = 1 << 30;  // 1 GiB

// A constant (random) value placed in the shared metadata to identify an
// already initialized memory segment.
constexpr uint32_t kGlobalCookie = 0x408305DC;

// The current version of the metadata. If updates are made that change the
// metadata, the version number can be queried to operate in a backward-
// compatible manner until the memory segment is completely re-initialized.
// Note: If you update the metadata in a non-backwards compatible way, reset
// `kCompatibleVersions`. Otherwise, add the previous version.
constexpr uint32_t kGlobalVersion = 3;
static constexpr uint32_t kOldCompatibleVersions[] = {2};

// Constant values placed in the block headers to indicate its state.
constexpr uint32_t kBlockCookieFree = 0;
constexpr uint32_t kBlockCookieQueue = 1;
constexpr uint32_t kBlockCookieWasted = 0x4B594F52;
constexpr uint32_t kBlockCookieAllocated = 0xC8799269;

// TODO(bcwhite): When acceptable, consider moving flags to std::atomic<char>
// types rather than combined bitfield.

// Flags stored in the flags_ field of the SharedMetadata structure below.
constexpr uint32_t kFlagCorrupt = 1 << 0;
constexpr uint32_t kFlagFull = 1 << 1;

bool CheckFlag(const volatile std::atomic<uint32_t>* flags, uint32_t flag) {
  uint32_t loaded_flags = flags->load(std::memory_order_relaxed);
  return (loaded_flags & flag) != 0;
}

void SetFlag(volatile std::atomic<uint32_t>* flags, uint32_t flag) {
  flags->fetch_or(flag, std::memory_order_relaxed);
}

}  // namespace

namespace base {

// The block-header is placed at the top of every allocation within the
// segment to describe the data that follows it.
struct PersistentMemoryAllocator::BlockHeader {
  std::atomic<uint32_t> size;     // Bytes in this block, including header.
  std::atomic<uint32_t> cookie;   // Constant marking completed allocation.
  std::atomic<uint32_t> type_id;  // Arbitrary number indicating data type.
  std::atomic<uint32_t> next;     // Pointer to the next block when iterating.
};

// The shared metadata exists once at the top of the memory segment to
// describe the state of the allocator to all processes. The size of this
// structure must be a multiple of 64-bits to ensure compatibility between
// architectures.
struct PersistentMemoryAllocator::SharedMetadata {
  volatile std::atomic<uint32_t> cookie;     // Marks initialized segment.
  volatile std::atomic<uint32_t> size;       // Total size of memory segment.
  volatile std::atomic<uint32_t> page_size;  // Paging size within segment.
  volatile std::atomic<uint32_t> version;    // Version code for upgrades.
  // Kept as plain `uint64_t` and read via `AtomicLoadPossiblyTearing64()` so
  // 32-bit read-only mappings never issue a 64-bit RMW load (e.g. cmpxchg8b).
  uint64_t id;                          // Arbitrary ID given by creator.
  volatile std::atomic<uint32_t> name;  // Reference to name string.
  uint32_t padding1;  // Pad-out read-only data to 64-bit alignment.

  // Above is read-only after first construction, though still accessed
  // atomically because a compromised process sharing the segment may modify it
  // concurrently. Below may be changed during normal operation. All shared
  // atomic fields are marked "volatile" to provide correct inter-process
  // behavior.

  // State of the memory, plus some padding to keep alignment.
  volatile std::atomic<uint8_t> memory_state;  // MemoryState enum values.
  uint8_t padding2[3];

  // Bitfield of information flags. Access to this should be done through
  // the CheckFlag() and SetFlag() methods defined above.
  volatile std::atomic<uint32_t> flags;

  // Offset/reference to first free space in segment.
  volatile std::atomic<uint32_t> freeptr;

  // The "iterable" queue is an M&S Queue as described here, append-only:
  // https://www.research.ibm.com/people/m/michael/podc-1996.pdf
  // `queue` needs to be 64-bit aligned and is itself a multiple of 64 bits.
  volatile std::atomic<uint32_t> tailptr;  // Last block of iteration queue.
  volatile BlockHeader queue;  // Empty block for linked-list head/tail.
};

// The `queue` block header is used to detect the "last node" so that zero/null
// can be used to indicate that it hasn't been added at all. It is part of
// the SharedMetadata structure which itself is always located at offset zero.
const PersistentMemoryAllocator::Reference
    PersistentMemoryAllocator::kReferenceQueue =
        offsetof(SharedMetadata, queue);

const base::FilePath::CharType PersistentMemoryAllocator::kFileExtension[] =
    FILE_PATH_LITERAL(".pma");

PersistentMemoryAllocator::Iterator::Iterator(
    const PersistentMemoryAllocator* allocator)
    : allocator_(allocator), last_record_(kReferenceQueue), record_count_(0) {}

PersistentMemoryAllocator::Iterator::Iterator(
    const PersistentMemoryAllocator* allocator,
    Reference starting_after)
    : allocator_(allocator), last_record_(0), record_count_(0) {
  Reset(starting_after);
}

PersistentMemoryAllocator::Iterator::~Iterator() = default;

void PersistentMemoryAllocator::Iterator::Reset() {
  last_record_.store(kReferenceQueue, std::memory_order_relaxed);
  record_count_.store(0, std::memory_order_relaxed);
}

void PersistentMemoryAllocator::Iterator::Reset(Reference starting_after) {
  if (starting_after == 0) {
    Reset();
    return;
  }

  last_record_.store(starting_after, std::memory_order_relaxed);
  record_count_.store(0, std::memory_order_relaxed);

  // Ensure that the starting point is a valid, iterable block (meaning it can
  // be read and has a non-zero "next" pointer).
  const volatile BlockHeader* block =
      allocator_->GetBlock(/*ref=*/starting_after, /*type_id=*/0, /*size=*/0,
                           /*queue_ok=*/false, /*free_ok=*/false);
  if (!block || block->next.load(std::memory_order_relaxed) == 0) {
    allocator_->DumpWithoutCrashing(/*ref=*/starting_after,
                                    /*expected_type=*/0,
                                    /*expected_size=*/0,
                                    /*dump_block_header=*/true);
  }
}

PersistentMemoryAllocator::Reference
PersistentMemoryAllocator::Iterator::GetLast() {
  Reference last = last_record_.load(std::memory_order_relaxed);
  if (last == kReferenceQueue) {
    return kReferenceNull;
  }
  return last;
}

PersistentMemoryAllocator::Reference
PersistentMemoryAllocator::Iterator::GetNext(uint32_t* type_return,
                                             size_t* alloc_size) {
  // Make a copy of the existing count of found-records, acquiring all changes
  // made to the allocator, notably "freeptr" (see comment in loop for why
  // the load of that value cannot be moved above here) that occurred during
  // any previous runs of this method, including those by parallel threads
  // that interrupted it. It pairs with the Release at the end of this method.
  //
  // Otherwise, if the compiler were to arrange the two loads such that
  // "count" was fetched _after_ "freeptr" then it would be possible for
  // this thread to be interrupted between them and other threads perform
  // multiple allocations, make-iterables, and iterations (with the included
  // increment of `record_count_`) culminating in the check at the bottom
  // mistakenly determining that a loop exists. Isn't this stuff fun?
  uint32_t count = record_count_.load(std::memory_order_acquire);

  Reference last = last_record_.load(std::memory_order_acquire);
  Reference next = 0;
  size_t next_size = 0;
  while (true) {
    const volatile BlockHeader* block =
        allocator_->GetBlock(/*ref=*/last, /*type_id=*/0, /*size=*/0,
                             /*queue_ok=*/true, /*free_ok=*/false);
    if (!block) {  // Invalid iterator state.
      return kReferenceNull;
    }

    // The compiler and CPU can freely reorder all memory accesses on which
    // there are no dependencies. It could, for example, move the load of
    // "freeptr" to above this point because there are no explicit dependencies
    // between it and "next". If it did, however, then another block could
    // be queued after that but before the following load meaning there is
    // one more queued block than the future "detect loop by having more
    // blocks that could fit before freeptr" will allow.
    //
    // By "acquiring" the "next" value here, it's synchronized to the enqueue
    // of the node which in turn is synchronized to the allocation (which sets
    // freeptr). Thus, the scenario above cannot happen.
    next = block->next.load(std::memory_order_acquire);
    if (next == kReferenceQueue) {  // No next allocation in queue.
      return kReferenceNull;
    }
    block = allocator_->GetBlock(/*ref=*/next, /*type_id=*/0, /*size=*/0,
                                 /*queue_ok=*/false, /*free_ok=*/false,
                                 /*alloc_size=*/&next_size);
    if (!block) {  // Memory is corrupt.
      allocator_->SetCorrupt();
      return kReferenceNull;
    }

    // Update the "last_record" pointer to be the reference being returned.
    // If it fails then another thread has already iterated past it so loop
    // again. Failing will also load the existing value into "last" so there
    // is no need to do another such load when the while-loop restarts. A
    // "strong" compare-exchange is used because failing unnecessarily would
    // mean repeating some fairly costly validations above.
    if (last_record_.compare_exchange_strong(
            last, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
      *type_return = block->type_id.load(std::memory_order_relaxed);
      break;
    }
  }

  // Memory corruption could cause a loop in the list. Such must be detected
  // so as to not cause an infinite loop in the caller. This is done by simply
  // making sure it doesn't iterate more times than the absolute maximum
  // number of allocations that could have been made. Callers are likely
  // to loop multiple times before it is detected but at least it stops.
  const uint32_t freeptr = std::min(
      allocator_->shared_meta()->freeptr.load(std::memory_order_relaxed),
      allocator_->mem_size_);
  const uint32_t max_records =
      freeptr / (sizeof(BlockHeader) + kAllocAlignment);
  if (count > max_records) {
    allocator_->SetCorrupt();
    return kReferenceNull;
  }

  // Increment the count and release the changes made above. It pairs with
  // the Acquire at the top of this method. Note that this operation is not
  // strictly synchonized with fetching of the object to return, which would
  // have to be done inside the loop and is somewhat complicated to achieve.
  // It does not matter if it falls behind temporarily so long as it never
  // gets ahead.
  record_count_.fetch_add(1, std::memory_order_release);
  if (alloc_size) {
    *alloc_size = next_size;
  }
  return next;
}

PersistentMemoryAllocator::Reference
PersistentMemoryAllocator::Iterator::GetNextOfType(uint32_t type_match,
                                                   size_t* alloc_size) {
  Reference ref;
  size_t size;
  uint32_t type_found;
  while ((ref = GetNext(&type_found, &size)) != 0) {
    if (type_found == type_match) {
      if (alloc_size) {
        *alloc_size = size;
      }
      return ref;
    }
  }
  return kReferenceNull;
}

// static
bool PersistentMemoryAllocator::IsMemoryAcceptable(const void* base,
                                                   size_t size,
                                                   size_t page_size,
                                                   bool readonly) {
  return ((base && reinterpret_cast<uintptr_t>(base) % kAllocAlignment == 0) &&
          (size >= sizeof(SharedMetadata) && size <= kSegmentMaxSize) &&
          (size % kAllocAlignment == 0 || readonly) &&
          (page_size == 0 || size % page_size == 0 || readonly));
}

PersistentMemoryAllocator::PersistentMemoryAllocator(void* base,
                                                     size_t size,
                                                     size_t page_size,
                                                     uint64_t id,
                                                     std::string_view name,
                                                     AccessMode access_mode)
    : PersistentMemoryAllocator(Memory(base, MEM_EXTERNAL),
                                size,
                                page_size,
                                id,
                                name,
                                access_mode) {}

PersistentMemoryAllocator::PersistentMemoryAllocator(Memory memory,
                                                     size_t size,
                                                     size_t page_size,
                                                     uint64_t id,
                                                     std::string_view name,
                                                     AccessMode access_mode)
    : mem_base_(static_cast<char*>(memory.base)),
      mem_type_(memory.type),
      mem_size_(checked_cast<uint32_t>(size)),
      mem_page_(checked_cast<uint32_t>((page_size ? page_size : size))),
      vm_page_size_(SysInfo::VMAllocationGranularity()),
      access_mode_(access_mode) {
  // These asserts ensure that the structures are 32/64-bit agnostic and meet
  // all the requirements of use within the allocator. They access private
  // definitions and so cannot be moved to the global scope.
  static_assert(sizeof(PersistentMemoryAllocator::BlockHeader) == 16,
                "struct is not portable across different natural word widths");
  static_assert(sizeof(PersistentMemoryAllocator::SharedMetadata) == 64,
                "struct is not portable across different natural word widths");

  static_assert(sizeof(BlockHeader) % kAllocAlignment == 0,
                "BlockHeader is not a multiple of kAllocAlignment");
  static_assert(sizeof(SharedMetadata) % kAllocAlignment == 0,
                "SharedMetadata is not a multiple of kAllocAlignment");
  static_assert(alignof(BlockHeader) <= kAllocAlignment,
                "BlockHeader alignment exceeds kAllocAlignment");
  static_assert(alignof(SharedMetadata) <= kAllocAlignment,
                "SharedMetadata alignment exceeds kAllocAlignment");
  static_assert(kReferenceQueue % kAllocAlignment == 0,
                "\"queue\" is not aligned properly; must be at end of struct");

  // Ensure that memory segment is of acceptable size.
  const bool readonly = access_mode == kReadOnly;
  CHECK(IsMemoryAcceptable(memory.base, size, page_size, readonly));

  // These atomics operate inter-process and so must be lock-free.
  static_assert(std::atomic<uint8_t>::is_always_lock_free,
                "inter-process atomics must be lock-free");
  static_assert(std::atomic<uint32_t>::is_always_lock_free,
                "inter-process atomics must be lock-free");
  CHECK(corrupt_.is_lock_free());

  // When calling SetCorrupt() during initialization, don't write to the memory
  // in kReadOnly and kReadWriteExisting modes.
  const bool allow_write_for_set_corrupt = (access_mode == kReadWrite);
  const uint32_t meta_cookie =
      shared_meta()->cookie.load(std::memory_order_acquire);
  if (meta_cookie != kGlobalCookie) {
    if (access_mode != kReadWrite) {
      SetCorrupt(allow_write_for_set_corrupt);
      return;
    }

    // This block is only executed when a completely new memory segment is
    // being initialized. It's unshared and single-threaded...
    bool is_corrupt =
        meta_cookie != 0 || shared_meta()->size != 0 ||
        shared_meta()->version != 0 ||
        shared_meta()->freeptr.load(std::memory_order_relaxed) != 0 ||
        shared_meta()->flags.load(std::memory_order_relaxed) != 0 ||
        AtomicLoadPossiblyTearing64(shared_meta()->id) != 0 ||
        shared_meta()->name != 0 || shared_meta()->tailptr != 0 ||
        shared_meta()->queue.cookie != 0 ||
        shared_meta()->queue.next.load(std::memory_order_relaxed) != 0;
    if (!is_corrupt &&
        mem_size_ >= sizeof(SharedMetadata) + sizeof(BlockHeader)) {
      volatile BlockHeader* const first_block =
          UNSAFE_TODO(reinterpret_cast<volatile BlockHeader*>(
              mem_base_ + sizeof(SharedMetadata)));
      is_corrupt = first_block->size != 0 || first_block->cookie != 0 ||
                   first_block->type_id.load(std::memory_order_relaxed) != 0 ||
                   first_block->next != 0;
    }
    if (is_corrupt) {
      // ...or something malicious has been playing with the metadata.
      CHECK(allow_write_for_set_corrupt);
      SetCorrupt(allow_write_for_set_corrupt);
    }

    // This is still safe to do even if corruption has been detected.
    shared_meta()->size = mem_size_;
    shared_meta()->page_size = mem_page_;
    shared_meta()->version = kGlobalVersion;
    shared_meta()->id = id;
    // Don't overwrite `freeptr` if it is set since we could have raced with
    // another allocator. In such a case, `freeptr` would get "rewinded", and
    // new objects would be allocated on top of already allocated objects.
    uint32_t empty_freeptr = 0;
    shared_meta()->freeptr.compare_exchange_strong(
        /*expected=*/empty_freeptr, /*desired=*/sizeof(SharedMetadata),
        /*success=*/std::memory_order_release,
        /*failure=*/std::memory_order_relaxed);

    // Set up the queue of iterable allocations.
    shared_meta()->queue.size = sizeof(BlockHeader);
    shared_meta()->queue.cookie = kBlockCookieQueue;
    shared_meta()->queue.next.store(kReferenceQueue, std::memory_order_release);
    shared_meta()->tailptr.store(kReferenceQueue, std::memory_order_release);
    shared_meta()->cookie.store(kGlobalCookie, std::memory_order_release);

    // Allocate space for the name so other processes can learn it.
    if (!name.empty()) {
      const size_t name_length = name.length() + 1;
      const Reference name_ref = Allocate(name_length, 0);
      char* name_cstr = GetAsArray<char>(name_ref, 0, name_length);
      if (name_cstr) {
        UNSAFE_TODO(memcpy(name_cstr, name.data(), name.length()));
      }
      shared_meta()->name.store(name_ref, std::memory_order_release);
    }

    shared_meta()->memory_state.store(MEMORY_INITIALIZED,
                                      std::memory_order_release);
  } else {
    const uint32_t meta_size =
        shared_meta()->size.load(std::memory_order_relaxed);
    const uint32_t meta_page_size =
        shared_meta()->page_size.load(std::memory_order_relaxed);
    const uint32_t meta_version =
        shared_meta()->version.load(std::memory_order_relaxed);
    if (meta_size == 0 || meta_page_size == 0 ||
        (meta_version != kGlobalVersion &&
         !std::ranges::contains(kOldCompatibleVersions, meta_version)) ||
        shared_meta()->freeptr.load(std::memory_order_relaxed) == 0 ||
        shared_meta()->tailptr == 0 || shared_meta()->queue.cookie == 0 ||
        shared_meta()->queue.next.load(std::memory_order_relaxed) == 0) {
      SetCorrupt(allow_write_for_set_corrupt);
    }
    if (!readonly) {
      // The allocator is attaching to a previously initialized segment of
      // memory. If the initialization parameters differ, make the best of it
      // by reducing the local construction parameters to match those of the
      // actual memory area. This ensures that the local object never tries to
      // write outside of the original bounds.
      // Because the fields are const to ensure that no code other than the
      // constructor makes changes to them as well as to give optimization hints
      // to the compiler, it's necessary to const-cast them for changes here.
      const uint32_t candidate_size = std::min(meta_size, mem_size_);
      const uint32_t candidate_page_size = std::min(meta_page_size, mem_page_);

      // Ensure that settings are still valid before applying the adjustments so
      // `mem_size_` and `mem_page_` are never clobbered to invalid values such
      // as 0.
      if (candidate_page_size != 0 &&
          IsMemoryAcceptable(memory.base, candidate_size, candidate_page_size,
                             readonly)) {
        *const_cast<uint32_t*>(&mem_size_) = candidate_size;
        *const_cast<uint32_t*>(&mem_page_) = candidate_page_size;
      } else {
        SetCorrupt(allow_write_for_set_corrupt);
      }
    }
  }
}

// It's strictly forbidden to do any memory access inside this destructor in
// case there is some issue with the underlying memory segment. The "Local"
// allocator makes use of this to allow deletion of the segment on the heap from
// within its destructor.
PersistentMemoryAllocator::~PersistentMemoryAllocator() = default;

uint64_t PersistentMemoryAllocator::Id() const {
  return AtomicLoadPossiblyTearing64(shared_meta()->id);
}

std::string_view PersistentMemoryAllocator::Name() const {
  Reference name_ref = shared_meta()->name.load(std::memory_order_acquire);
  size_t alloc_size = 0;
  const char* name_cstr = GetAsArray<char>(
      name_ref, 0, PersistentMemoryAllocator::kSizeAny, &alloc_size);
  return StringViewAt(name_cstr, /*offset=*/0, alloc_size);
}

void PersistentMemoryAllocator::CreateTrackingHistograms(
    std::string_view name) {
  if (name.empty() || access_mode_ == kReadOnly) {
    return;
  }

  DCHECK(!used_histogram_);
  used_histogram_ = LinearHistogram::FactoryGet(
      base::StrCat({"UMA.PersistentAllocator.", name, ".UsedPct"}), 1, 101, 21,
      HistogramBase::kUmaTargetedHistogramFlag);
}

void PersistentMemoryAllocator::Flush(bool sync) {
  const size_t used_bytes = used();
  if (used_bytes > 0) {
    FlushPartialRange(0, used_bytes, sync);
  }
}

void PersistentMemoryAllocator::FlushBlock(Reference ref, bool sync) {
  size_t alloc_size = 0;
  const volatile BlockHeader* block =
      GetBlock(ref, kTypeIdAny, /*size=*/0, /*queue_ok=*/false,
               /*free_ok=*/false, &alloc_size);
  if (!block) {
    return;
  }
  FlushPartialRange(ref, sizeof(BlockHeader) + alloc_size, sync);
}

span<const uint8_t> PersistentMemoryAllocator::bytes() const {
  return UNSAFE_TODO({static_cast<const uint8_t*>(data()), size()});
}

void PersistentMemoryAllocator::SetMemoryState(uint8_t memory_state) {
  shared_meta()->memory_state.store(memory_state, std::memory_order_relaxed);
  FlushPartialRange(0, sizeof(SharedMetadata), false);
}

uint8_t PersistentMemoryAllocator::GetMemoryState() const {
  return shared_meta()->memory_state.load(std::memory_order_relaxed);
}

size_t PersistentMemoryAllocator::used() const {
  return std::min(shared_meta()->freeptr.load(std::memory_order_relaxed),
                  mem_size_);
}

PersistentMemoryAllocator::Reference PersistentMemoryAllocator::GetAsReference(
    const void* memory,
    uint32_t type_id) const {
  uintptr_t address = reinterpret_cast<uintptr_t>(memory);
  if (address < reinterpret_cast<uintptr_t>(mem_base_)) {
    return kReferenceNull;
  }

  uintptr_t offset = address - reinterpret_cast<uintptr_t>(mem_base_);
  if (offset >= mem_size_ || offset < sizeof(BlockHeader)) {
    return kReferenceNull;
  }

  Reference ref = static_cast<Reference>(offset) - sizeof(BlockHeader);
  if (!GetBlockData(ref, type_id, kSizeAny)) {
    return kReferenceNull;
  }

  return ref;
}

uint32_t PersistentMemoryAllocator::GetType(Reference ref) const {
  const volatile BlockHeader* const block = GetBlock(
      ref, /*type_id=*/0, /*size=*/0, /*queue_ok=*/false, /*free_ok=*/false);
  if (!block) {
    return 0;
  }
  return block->type_id.load(std::memory_order_relaxed);
}

bool PersistentMemoryAllocator::ChangeType(Reference ref,
                                           uint32_t to_type_id,
                                           uint32_t from_type_id,
                                           bool clear) {
  DCHECK_NE(access_mode_, kReadOnly);
  size_t alloc_size = 0;
  volatile BlockHeader* const block =
      GetBlock(ref, /*type_id=*/0, /*size=*/0, /*queue_ok=*/false,
               /*free_ok=*/false, &alloc_size);
  if (!block) {
    return false;
  }

  // "Strong" exchanges are used below because there is no loop that can retry
  // in the wake of spurious failures possible with "weak" exchanges. It is,
  // in aggregate, an "acquire-release" operation so no memory accesses can be
  // reordered either before or after this method (since changes based on type
  // could happen on either side).

  if (clear) {
    // If clearing the memory, first change it to the "transitioning" type so
    // there can be no confusion by other threads. After the memory is cleared,
    // it can be changed to its final type.
    if (!block->type_id.compare_exchange_strong(
            from_type_id, kTypeIdTransitioning, std::memory_order_acquire,
            std::memory_order_acquire)) {
      // Existing type wasn't what was expected: fail (with no changes)
      return false;
    }

    // Clear the memory in an atomic manner. Using "release" stores force
    // every write to be done after the ones before it. This is better than
    // using memset because (a) it supports "volatile" and (b) it creates a
    // reliable pattern upon which other threads may rely.
    volatile std::atomic<int>* data =
        UNSAFE_TODO(reinterpret_cast<volatile std::atomic<int>*>(
            reinterpret_cast<volatile char*>(block) + sizeof(BlockHeader)));
    const size_t words = alloc_size / sizeof(int);
    DCHECK_EQ(0U, alloc_size % sizeof(int));
    for (size_t i = 0; i < words; ++i) {
      data->store(0, std::memory_order_release);
      UNSAFE_TODO(++data);
    }

    // If the destination type is "transitioning" then skip the final exchange.
    if (to_type_id == kTypeIdTransitioning) {
      return true;
    }

    // Finish the change to the desired type.
    from_type_id = kTypeIdTransitioning;  // Exchange needs modifiable original.
    bool success = block->type_id.compare_exchange_strong(
        from_type_id, to_type_id, std::memory_order_release,
        std::memory_order_relaxed);
    DCHECK(success);  // Should never fail.
    return success;
  }

  // One step change to the new type. Will return false if the existing value
  // doesn't match what is expected.
  return block->type_id.compare_exchange_strong(from_type_id, to_type_id,
                                                std::memory_order_acq_rel,
                                                std::memory_order_acquire);
}

// static
std::string_view PersistentMemoryAllocator::StringViewAt(const void* object,
                                                         size_t offset,
                                                         size_t alloc_size) {
  if (!object || offset >= alloc_size) {
    return "";
  }
  const char* const cstr =
      UNSAFE_TODO(static_cast<const char*>(object) + offset);
  return std::string_view(cstr,
                          UNSAFE_TODO(strnlen(cstr, alloc_size - offset - 1)));
}

PersistentMemoryAllocator::Reference PersistentMemoryAllocator::Allocate(
    size_t req_size,
    uint32_t type_id,
    size_t* alloc_size) {
  return AllocateImpl(req_size, type_id, alloc_size);
}

PersistentMemoryAllocator::Reference PersistentMemoryAllocator::AllocateImpl(
    size_t req_size,
    uint32_t type_id,
    size_t* alloc_size) {
  DCHECK_NE(access_mode_, kReadOnly);

  // Validate req_size to ensure it won't overflow when used as 32-bit value.
  if (req_size > kSegmentMaxSize - sizeof(BlockHeader)) {
    this->DumpWithoutCrashing(/*ref=*/0, type_id, req_size,
                              /*dump_block_header=*/false);
    return kReferenceNull;
  }

  // Round up the requested size, plus header, to the next allocation alignment.
  size_t size = bits::AlignUp(req_size + sizeof(BlockHeader), kAllocAlignment);
  if (size <= sizeof(BlockHeader) || size > mem_page_) {
    this->DumpWithoutCrashing(/*ref=*/0, type_id, req_size,
                              /*dump_block_header=*/false);
    return kReferenceNull;
  }

  // Get the current start of unallocated memory. Other threads may
  // update this at any time and cause us to retry these operations.
  // This value should be treated as "const" to avoid confusion through
  // the code below but recognize that any failed compare-exchange operation
  // involving it will cause it to be loaded with a more recent value. The
  // code should either exit or restart the loop in that case.
  /* const */ uint32_t freeptr =
      shared_meta()->freeptr.load(std::memory_order_acquire);

  // Allocation is lockless so we do all our caculation and then, if saving
  // indicates a change has occurred since we started, scrap everything and
  // start over.
  for (;;) {
    if (IsCorrupt()) {
      return kReferenceNull;
    }

    if (freeptr > mem_size_) {
      SetCorrupt();
      return kReferenceNull;
    }
    if (size > mem_size_ - freeptr) {
      SetFlag(&shared_meta()->flags, kFlagFull);
      return kReferenceNull;
    }

    // Get pointer to the "free" block. If something has been allocated since
    // the load of freeptr above, it is still safe as nothing will be read or
    // written to that location until after the compare-exchange below.
    volatile BlockHeader* const block =
        GetBlock(/*ref=*/freeptr, /*type_id=*/0, /*size=*/0, /*queue_ok=*/false,
                 /*free_ok=*/true);
    if (!block) {
      SetCorrupt();
      return kReferenceNull;
    }

    // An allocation cannot cross page boundaries. If it would, create a
    // "wasted" block and begin again at the top of the next page. This
    // area could just be left empty but we fill in the block header just
    // for completeness sake.
    const uint32_t page_free = mem_page_ - freeptr % mem_page_;
    if (size > page_free) {
      if (page_free <= sizeof(BlockHeader)) {
        SetCorrupt();
        return kReferenceNull;
      }

      // TODO(crbug.com/40064026): With the current state of the code, this
      // code path should not be reached. However, crash reports have been
      // hinting that it is. Add crash keys to investigate this.
      const auto* allocator = GlobalHistogramAllocator::Get();
      SCOPED_CRASH_KEY_STRING256(
          PMA, "file_name",
          allocator && allocator->HasPersistentLocation()
              ? allocator->GetPersistentLocation().BaseName().AsUTF8Unsafe()
              : "N/A");
      // It is not thread-safe to read from the block header.
      this->DumpWithoutCrashing(/*ref=*/freeptr,
                                /*expected_type=*/type_id,
                                /*expected_size=*/req_size,
                                /*dump_block_header=*/false);

      const uint32_t new_freeptr = freeptr + page_free;
      if (shared_meta()->freeptr.compare_exchange_strong(
              freeptr, new_freeptr, std::memory_order_acq_rel,
              std::memory_order_acquire)) {
        block->size = page_free;
        block->cookie = kBlockCookieWasted;
      }
      continue;
    }

    // Don't leave a slice at the end of a page too small for anything. This
    // can result in an allocation up to two alignment-sizes greater than the
    // minimum required by requested-size + header + alignment.
    if (page_free - size < sizeof(BlockHeader) + kAllocAlignment) {
      size = page_free;
      if (size > mem_size_ - freeptr) {
        SetCorrupt();
        return kReferenceNull;
      }
    }

    // This cast is safe because (freeptr + size) <= mem_size_.
    const uint32_t new_freeptr = static_cast<uint32_t>(freeptr + size);

    // Save our work. Try again if another thread has completed an allocation
    // while we were processing. A "weak" exchange would be permissable here
    // because the code will just loop and try again but the above processing
    // is significant so make the extra effort of a "strong" exchange.
    if (!shared_meta()->freeptr.compare_exchange_strong(
            freeptr, new_freeptr, std::memory_order_acq_rel,
            std::memory_order_acquire)) {
      continue;
    }

    // Given that all memory was zeroed before ever being given to an instance
    // of this class and given that we only allocate in a monotomic fashion
    // going forward, it must be that the newly allocated block is completely
    // full of zeros. If we find anything in the block header that is NOT a
    // zero then something must have previously run amuck through memory,
    // writing beyond the allocated space and into unallocated space.
    if (block->size.load(std::memory_order_relaxed) != 0 ||
        block->cookie.load(std::memory_order_relaxed) != kBlockCookieFree ||
        block->type_id.load(std::memory_order_relaxed) != 0 ||
        block->next.load(std::memory_order_relaxed) != 0) {
      SetCorrupt();
      return kReferenceNull;
    }

    // Make sure the memory exists by writing to the first byte of every memory
    // page it touches beyond the one containing the block header itself.
    // As the underlying storage is often memory mapped from disk or shared
    // space, sometimes things go wrong and those address don't actually exist
    // leading to a SIGBUS (or Windows equivalent) at some arbitrary location
    // in the code. This should concentrate all those failures into this
    // location for easy tracking and, eventually, proper handling.
    volatile char* mem_end =
        UNSAFE_TODO(reinterpret_cast<volatile char*>(block) + size);
    volatile char* mem_begin = reinterpret_cast<volatile char*>(
        (reinterpret_cast<uintptr_t>(block) + sizeof(BlockHeader) +
         (vm_page_size_ - 1)) &
        ~static_cast<uintptr_t>(vm_page_size_ - 1));
    for (volatile char* memory = mem_begin; memory < mem_end;
         UNSAFE_TODO(memory += vm_page_size_)) {
      // It's required that a memory segment start as all zeros and thus the
      // newly allocated block is all zeros at this point. Thus, writing a
      // zero to it allows testing that the memory exists without actually
      // changing its contents. The compiler doesn't know about the requirement
      // and so cannot optimize-away these writes.
      *memory = 0;
    }

    // Load information into the block header. Store `size` and `type_id` before
    // releasing `cookie` so any concurrent reader observing
    // `kBlockCookieAllocated` sees a consistent header.
    // `size` is at most kSegmentMaxSize, so this cast is safe.
    block->size.store(static_cast<uint32_t>(size), std::memory_order_relaxed);
    block->type_id.store(type_id, std::memory_order_relaxed);
    block->cookie.store(kBlockCookieAllocated, std::memory_order_release);

    // Return the allocation size if requested.
    if (alloc_size) {
      *alloc_size = size - sizeof(BlockHeader);
    }
    return freeptr;
  }
}

void PersistentMemoryAllocator::GetMemoryInfo(MemoryInfo* meminfo) const {
  const uint32_t freeptr = std::min(
      shared_meta()->freeptr.load(std::memory_order_relaxed), mem_size_);
  const uint32_t remaining =
      std::max(mem_size_ - freeptr, static_cast<uint32_t>(sizeof(BlockHeader)));
  meminfo->total = mem_size_;
  meminfo->free = remaining - sizeof(BlockHeader);
}

void PersistentMemoryAllocator::MakeIterable(Reference ref) {
  DCHECK_NE(access_mode_, kReadOnly);
  if (IsCorrupt()) {
    return;
  }
  volatile BlockHeader* block = GetBlock(ref, /*type_id=*/0, /*size=*/0,
                                         /*queue_ok=*/false, /*free_ok=*/false);
  if (!block) {  // invalid reference
    return;
  }

  Reference empty_ref = 0;
  if (!block->next.compare_exchange_strong(
          /*expected=*/empty_ref, /*desired=*/kReferenceQueue,
          /*success=*/std::memory_order_acq_rel,
          /*failure=*/std::memory_order_acquire)) {
    // Already iterable (or another thread is currently making this iterable).
    return;
  }

  // Try to add this block to the tail of the queue. May take multiple tries.
  // If so, tail will be automatically updated with a more recent value during
  // compare-exchange operations.
  uint32_t tail = shared_meta()->tailptr.load(std::memory_order_acquire);
  // Track a power-of-2 checkpoint (Brent's cycle detection) to catch static
  // cycles in O(cycle_length) iterations, plus a lazy `max_records` cap to
  // bound dynamic tampering.
  uint32_t cycle_anchor = tail;
  uint32_t cycle_power = 1;
  uint32_t max_records = 0;
  for (uint32_t iterations = 0;; ++iterations) {
    // `ref` has not been linked into the queue yet, so `tailptr` pointing to
    // it indicates corruption and would otherwise link `ref` to itself.
    if (tail == ref) {
      SetCorrupt();
      return;
    }

    // Acquire the current tail-pointer released by previous call to this
    // method and validate it.
    block = GetBlock(/*ref=*/tail, /*type_id=*/0, /*size=*/0, /*queue_ok=*/true,
                     /*free_ok=*/false);
    if (!block) {
      SetCorrupt();
      return;
    }

    // Try to insert the block at the tail of the queue. The tail node always
    // has an existing value of kReferenceQueue; if that is somehow not the
    // existing value then another thread has acted in the meantime. A "strong"
    // exchange is necessary so the "else" block does not get executed when
    // that is not actually the case (which can happen with a "weak" exchange).
    uint32_t next = kReferenceQueue;  // Will get replaced with existing value.
    if (block->next.compare_exchange_strong(
            next, ref, std::memory_order_acq_rel, std::memory_order_acquire)) {
      // Update the tail pointer to the new offset. If the "else" clause did
      // not exist, then this could be a simple Release_Store to set the new
      // value but because it does, it's possible that other threads could add
      // one or more nodes at the tail before reaching this point. We don't
      // have to check the return value because it either operates correctly
      // or the exact same operation has already been done (by the "else"
      // clause) on some other thread.
      shared_meta()->tailptr.compare_exchange_strong(
          tail, ref, std::memory_order_release, std::memory_order_relaxed);
      return;
    }

    if (IsCorrupt()) {
      return;
    }

    // Reject null or trivial self/pre-linked references before advancing
    // `tailptr`, and bound total retries by the maximum number of blocks that
    // could fit before `freeptr` (`used()`). `used()` must be read inside the
    // retry path (after the acquire failure on `block->next`) so concurrent
    // allocations made since loop entry are reflected.
    if (next == kReferenceNull || next == tail || next == ref) {
      SetCorrupt();
      return;
    }
    if (iterations >= max_records) {
      max_records = static_cast<uint32_t>(
          used() / (sizeof(BlockHeader) + kAllocAlignment));
      if (iterations >= max_records) {
        SetCorrupt();
        return;
      }
    }

    // In the unlikely case that a thread crashed or was killed between the
    // update of "next" and the update of "tailptr", it is necessary to
    // perform the operation that would have been done. There's no explicit
    // check for crash/kill which means that this operation may also happen
    // even when the other thread is in perfect working order which is what
    // necessitates the CompareAndSwap above.
    if (shared_meta()->tailptr.compare_exchange_strong(
            tail, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
      // `compare_exchange_strong` leaves `tail` unchanged on success; advance
      // it to `next` so the next iteration does not redundantly retry the old
      // tail and so `tail` strictly progresses on every iteration.
      tail = next;
    }

    // In a valid append-only queue, `tail` advances strictly forward on every
    // retry, so revisiting `cycle_anchor` proves a cycle or backward tampering.
    if (tail == cycle_anchor) {
      SetCorrupt();
      return;
    }
    if (iterations + 1 == cycle_power) {
      cycle_anchor = tail;
      cycle_power *= 2;
    }
  }
}

// The "corrupted" state is held both locally and globally (shared). The
// shared flag can't be trusted since a malicious actor could overwrite it.
// Because corruption can be detected during read-only operations such as
// iteration, this method may be called by other "const" methods. In this
// case, it's safe to discard the constness and modify the local flag and
// maybe even the shared flag if the underlying data isn't actually read-only.
void PersistentMemoryAllocator::SetCorrupt(bool allow_write) const {
  if (!corrupt_.load(std::memory_order_relaxed) &&
      !CheckFlag(
          const_cast<volatile std::atomic<uint32_t>*>(&shared_meta()->flags),
          kFlagCorrupt)) {
    LOG(ERROR) << "Corruption detected in shared-memory segment.";
  }

  corrupt_.store(true, std::memory_order_relaxed);
  if (allow_write && access_mode_ != kReadOnly) {
    SetFlag(const_cast<volatile std::atomic<uint32_t>*>(&shared_meta()->flags),
            kFlagCorrupt);
  }
}

bool PersistentMemoryAllocator::IsCorrupt() const {
  if (corrupt_.load(std::memory_order_relaxed)) {
    return true;
  }
  if (CheckFlag(&shared_meta()->flags, kFlagCorrupt)) {
    // Set the local flag if we found the flag in the data.
    SetCorrupt(/*allow_write=*/false);
    return true;
  }
  return false;
}

bool PersistentMemoryAllocator::IsFull() const {
  return CheckFlag(&shared_meta()->flags, kFlagFull);
}

const volatile PersistentMemoryAllocator::BlockHeader*
PersistentMemoryAllocator::GetBlock(Reference ref,
                                    uint32_t type_id,
                                    size_t size,
                                    bool queue_ok,
                                    bool free_ok,
                                    size_t* alloc_size) const {
  // The caller cannot request `alloc_size` if `queue_ok` or `free_ok`.
  CHECK(!(alloc_size && (queue_ok || free_ok)));

  // Handle special cases.
  if (ref == kReferenceQueue && queue_ok) {
    return UNSAFE_TODO(
        reinterpret_cast<const volatile BlockHeader*>(mem_base_ + ref));
  }

  // Validation of parameters.
  if (ref < sizeof(SharedMetadata)) {
    return nullptr;
  }
  if (ref % kAllocAlignment != 0) {
    return nullptr;
  }
  if (!base::CheckAdd(size, sizeof(BlockHeader)).AssignIfValid(&size)) {
    return nullptr;
  }
  uint32_t total_size;
  if (!base::CheckAdd(ref, size).AssignIfValid(&total_size)) {
    return nullptr;
  }
  if (total_size > mem_size_) {
    return nullptr;
  }

  const volatile BlockHeader* const block =
      UNSAFE_TODO(reinterpret_cast<volatile BlockHeader*>(mem_base_ + ref));

  // Validation of referenced block-header.
  if (!free_ok) {
    if (block->cookie.load(std::memory_order_acquire) !=
        kBlockCookieAllocated) {
      return nullptr;
    }
    const uint32_t block_size = block->size.load(std::memory_order_relaxed);
    if (block_size < size || block_size <= sizeof(BlockHeader) ||
        block_size % kAllocAlignment != 0) {
      // The serialized `block_size` either underflows or misaligns the block.
      return nullptr;
    }
    // Find a validate the end of the block.
    uint32_t block_end_ref;
    if (!base::CheckAdd(ref, block_size).AssignIfValid(&block_end_ref)) {
      return nullptr;
    }
    if (block_end_ref > mem_size_) {
      // The end of the alloc extends beyond the allocator's bounds.
      SetCorrupt();
      return nullptr;
    }
    if (type_id != 0 &&
        block->type_id.load(std::memory_order_relaxed) != type_id) {
      return nullptr;
    }
    // Return `alloc_size` if requested by the caller.
    if (alloc_size) {
      *alloc_size = block_size - sizeof(BlockHeader);
    }
  }

  // Return pointer to block data.
  return block;
}

void PersistentMemoryAllocator::FlushPartialRange(size_t offset,
                                                  size_t length,
                                                  bool sync) {
  // Generally there is nothing to do as every write is done through volatile
  // memory with atomic instructions to guarantee consistency. This (virtual)
  // method exists so that derived classes can do special things, such as tell
  // the OS to write changes to disk now rather than when convenient.
}

uint32_t PersistentMemoryAllocator::freeptr() const {
  return shared_meta()->freeptr.load(std::memory_order_relaxed);
}

uint32_t PersistentMemoryAllocator::version() const {
  return shared_meta()->version;
}

const volatile void* PersistentMemoryAllocator::GetBlockData(
    Reference ref,
    uint32_t type_id,
    size_t size,
    size_t* alloc_size) const {
  DCHECK(size > 0);
  const volatile BlockHeader* block = GetBlock(
      ref, type_id, size, /*queue_ok=*/false, /*free_ok=*/false, alloc_size);
  if (!block) {
    return nullptr;
  }
  return UNSAFE_TODO(reinterpret_cast<const volatile char*>(block) +
                     sizeof(BlockHeader));
}

void PersistentMemoryAllocator::UpdateTrackingHistograms() {
  DCHECK_NE(access_mode_, kReadOnly);
  if (used_histogram_) {
    MemoryInfo meminfo;
    GetMemoryInfo(&meminfo);
    HistogramBase::Sample32 used_percent = static_cast<HistogramBase::Sample32>(
        ((meminfo.total - meminfo.free) * 100ULL / meminfo.total));
    used_histogram_->Add(used_percent);
  }
}

void PersistentMemoryAllocator::DumpWithoutCrashing(
    [[maybe_unused]] Reference ref,
    [[maybe_unused]] uint32_t expected_type,
    [[maybe_unused]] size_t expected_size,
    [[maybe_unused]] bool dump_block_header) const {
  SCOPED_CRASH_KEY_STRING32(PMA, "name", Name());
  SCOPED_CRASH_KEY_NUMBER(PMA, "memory_size", size());
  SCOPED_CRASH_KEY_NUMBER(PMA, "page_size", page_size());
  SCOPED_CRASH_KEY_BOOL(PMA, "is_full", IsFull());
  SCOPED_CRASH_KEY_BOOL(PMA, "is_corrupted", IsCorrupt());
  SCOPED_CRASH_KEY_NUMBER(PMA, "freeptr", freeptr());
  SCOPED_CRASH_KEY_NUMBER(
      PMA, "global_cookie",
      static_cast<const volatile SharedMetadata*>(shared_meta())->cookie);
  SCOPED_CRASH_KEY_NUMBER(PMA, "ref", ref);
  SCOPED_CRASH_KEY_NUMBER(PMA, "expected_type", expected_type);
  SCOPED_CRASH_KEY_NUMBER(PMA, "expected_size", expected_size);

  const volatile BlockHeader* const block =
      dump_block_header ? GetBlock(ref, /*type_id=*/expected_type,
                                   /*size=*/expected_size, /*queue_ok=*/false,
                                   /*free_ok=*/false)
                        : nullptr;
  std::string_view unknown = dump_block_header ? "unknown" : "N/A";

  SCOPED_CRASH_KEY_STRING32(PMA, "block_size",
                            block ? NumberToString(block->size) : unknown);
  SCOPED_CRASH_KEY_STRING32(PMA, "block_cookie",
                            block ? NumberToString(block->cookie) : unknown);
  SCOPED_CRASH_KEY_STRING32(PMA, "block_type_id",
                            block ? NumberToString(block->type_id) : unknown);
  SCOPED_CRASH_KEY_STRING32(PMA, "block_next",
                            block ? NumberToString(block->next) : unknown);
  ::base::debug::DumpWithoutCrashing();
}

//----- LocalPersistentMemoryAllocator -----------------------------------------

LocalPersistentMemoryAllocator::LocalPersistentMemoryAllocator(
    size_t size,
    uint64_t id,
    std::string_view name)
    : PersistentMemoryAllocator(AllocateLocalMemory(size, name),
                                size,
                                0,
                                id,
                                name,
                                kReadWrite) {}

LocalPersistentMemoryAllocator::~LocalPersistentMemoryAllocator() {
  DeallocateLocalMemory(const_cast<char*>(mem_base_), mem_size_, mem_type_);
}

// static
PersistentMemoryAllocator::Memory
LocalPersistentMemoryAllocator::AllocateLocalMemory(size_t size,
                                                    std::string_view name) {
  void* address;

#if BUILDFLAG(IS_WIN)
  address =
      ::VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  if (address) {
    return Memory(address, MEM_VIRTUAL);
  }
#elif BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
  // MAP_ANON is deprecated on Linux but MAP_ANONYMOUS is not universal on Mac.
  // MAP_SHARED is not available on Linux <2.4 but required on Mac.
  address = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_ANON | MAP_SHARED,
                   -1, 0);
  if (address != MAP_FAILED) {
#if BUILDFLAG(IS_ANDROID)
    // Allow the anonymous memory region allocated by mmap(MAP_ANON) to be
    // identified in /proc/$PID/smaps.  This helps improve visibility into
    // Chrome's memory usage on Android.
    const std::string arena_name = base::StrCat({"persistent:", name});
    prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, address, size, arena_name.c_str());
#endif
    return Memory(address, MEM_VIRTUAL);
  }
#else
#error This architecture is not (yet) supported.
#endif

  // As a last resort, just allocate the memory from the heap. This will
  // achieve the same basic result but the acquired memory has to be
  // explicitly zeroed and thus realized immediately (i.e. all pages are
  // added to the process now istead of only when first accessed).
  address = malloc(size);
  DPCHECK(address);
  UNSAFE_TODO(memset(address, 0, size));
  return Memory(address, MEM_MALLOC);
}

// static
void LocalPersistentMemoryAllocator::DeallocateLocalMemory(void* memory,
                                                           size_t size,
                                                           MemoryType type) {
  if (type == MEM_MALLOC) {
    free(memory);
    return;
  }

  DCHECK_EQ(MEM_VIRTUAL, type);
#if BUILDFLAG(IS_WIN)
  BOOL success = ::VirtualFree(memory, 0, MEM_RELEASE);
  DCHECK(success);
#elif BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
  int result = ::munmap(memory, size);
  DCHECK_EQ(0, result);
#else
#error This architecture is not (yet) supported.
#endif
}

//----- WritableSharedPersistentMemoryAllocator --------------------------------

WritableSharedPersistentMemoryAllocator::
    WritableSharedPersistentMemoryAllocator(
        base::WritableSharedMemoryMapping memory,
        uint64_t id,
        std::string_view name)
    : PersistentMemoryAllocator(Memory(memory.data(), MEM_SHARED),
                                memory.size(),
                                0,
                                id,
                                name,
                                kReadWrite),
      shared_memory_(std::move(memory)) {}

WritableSharedPersistentMemoryAllocator::
    ~WritableSharedPersistentMemoryAllocator() = default;

// static
bool WritableSharedPersistentMemoryAllocator::IsSharedMemoryAcceptable(
    const base::WritableSharedMemoryMapping& memory) {
  return IsMemoryAcceptable(memory.data(), memory.size(), 0, false);
}

//----- ReadOnlySharedPersistentMemoryAllocator --------------------------------

ReadOnlySharedPersistentMemoryAllocator::
    ReadOnlySharedPersistentMemoryAllocator(
        base::ReadOnlySharedMemoryMapping memory,
        uint64_t id,
        std::string_view name)
    : PersistentMemoryAllocator(
          Memory(const_cast<uint8_t*>(memory.data()), MEM_SHARED),
          memory.size(),
          0,
          id,
          name,
          kReadOnly),
      shared_memory_(std::move(memory)) {}

ReadOnlySharedPersistentMemoryAllocator::
    ~ReadOnlySharedPersistentMemoryAllocator() = default;

// static
bool ReadOnlySharedPersistentMemoryAllocator::IsSharedMemoryAcceptable(
    const base::ReadOnlySharedMemoryMapping& memory) {
  return IsMemoryAcceptable(memory.data(), memory.size(), 0, true);
}

//----- FilePersistentMemoryAllocator ------------------------------------------

FilePersistentMemoryAllocator::FilePersistentMemoryAllocator(
    std::unique_ptr<MemoryMappedFile> file,
    size_t max_size,
    uint64_t id,
    std::string_view name,
    AccessMode access_mode)
    : PersistentMemoryAllocator(
          Memory(file->mutable_bytes().data(), MEM_FILE),
          max_size != 0 ? max_size : file->mutable_bytes().size(),
          0,
          id,
          name,
          access_mode),
      mapped_file_(std::move(file)) {}

FilePersistentMemoryAllocator::~FilePersistentMemoryAllocator() = default;

// static
bool FilePersistentMemoryAllocator::IsFileAcceptable(
    const MemoryMappedFile& file,
    bool readonly) {
  const base::span<const uint8_t> bytes = file.bytes();
  return IsMemoryAcceptable(bytes.data(), bytes.size(), 0, readonly);
}

void FilePersistentMemoryAllocator::Cache() {
  // Since this method is expected to load data from permanent storage
  // into memory, blocking I/O may occur.
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  // Calculate begin/end addresses so that the first byte of every page
  // in that range can be read. Keep within the used space. The `volatile`
  // keyword makes it so the compiler can't make assumptions about what is
  // in a given memory location and thus possibly avoid the read.
  const volatile char* mem_end = UNSAFE_TODO(mem_base_ + used());
  const volatile char* mem_begin = mem_base_;

  // Iterate over the memory a page at a time, reading the first byte of
  // every page. The values are added to a `total` so that the compiler
  // can't omit the read.
  int total = 0;
  for (const volatile char* memory = mem_begin; memory < mem_end;
       UNSAFE_TODO(memory += vm_page_size_)) {
    total += *memory;
  }

  // Tell the compiler that `total` is used so that it can't optimize away
  // the memory accesses above.
  debug::Alias(&total);
}

void FilePersistentMemoryAllocator::FlushPartialRange(size_t offset,
                                                      size_t length,
                                                      bool sync) {
#if BUILDFLAG(IS_FUCHSIA)
  // Fuchsia's POSIX compatibility layer does not implement msync().
  return;
#else
  if (IsReadonly() || length == 0) {
    return;
  }
  DCHECK_LE(offset, size());
  DCHECK_LE(length, size() - offset);

  std::optional<base::ScopedBlockingCall> scoped_blocking_call;
  if (sync) {
    scoped_blocking_call.emplace(FROM_HERE, base::BlockingType::MAY_BLOCK);
  }

#if BUILDFLAG(IS_WIN)
  // Windows doesn't support asynchronous flush.
  scoped_blocking_call.emplace(FROM_HERE, base::BlockingType::MAY_BLOCK);
  const span<const uint8_t> range = bytes().subspan(offset, length);
  BOOL success = ::FlushViewOfFile(range.data(), range.size());
  DPCHECK(success);
  // FlushViewOfFile() writes modified pages only to the operating system's
  // file cache, not to physical storage. For synchronous flushes, commit the
  // cache buffers to disk via FlushFileBuffers() to guarantee durability
  // against sudden power loss or system crashes if the feature is enabled.
  if (sync && mapped_file_->file().IsValid() &&
      base::FeatureList::IsEnabled(features::kFlushFileBuffersOnSyncFlush)) {
    ::FlushFileBuffers(mapped_file_->file().GetPlatformFile());
  }
#elif BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_POSIX)
  // msync() requires the start address to be aligned to the OS page size.
  // Round `offset` down and `offset + length` up to page boundaries, clamped
  // to `size()`.
  const size_t aligned_offset = bits::AlignDown(offset, vm_page_size_);
  const size_t aligned_end =
      std::min(bits::AlignUp(offset + length, vm_page_size_), size());
  const span<uint8_t> range = mapped_file_->mutable_bytes().subspan(
      aligned_offset, aligned_end - aligned_offset);
  // MS_INVALIDATE is omitted because it forces cached mapped pages to be
  // dropped, triggering unnecessary page faults and re-reads on subsequent
  // accesses. On POSIX and Apple platforms (Linux, ChromeOS, Android, macOS,
  // iOS), MAP_SHARED mappings operate directly on the kernel's unified page
  // cache, so other processes already observe writes without requiring cache
  // invalidation.
  int result = ::msync(range.data(), range.size(), sync ? MS_SYNC : MS_ASYNC);
  DPCHECK(result == 0);
#else
#error Unsupported OS.
#endif
#endif  // BUILDFLAG(IS_FUCHSIA)
}

//----- DelayedPersistentAllocation --------------------------------------------

DelayedPersistentAllocation::DelayedPersistentAllocation(
    PersistentMemoryAllocator* allocator,
    std::atomic<Reference>* ref,
    uint32_t type,
    size_t size,
    size_t offset)
    : allocator_(allocator),
      type_(type),
      size_(checked_cast<uint32_t>(size)),
      offset_(checked_cast<uint32_t>(offset)),
      reference_(ref) {
  DCHECK(allocator_);
  DCHECK_NE(0U, type_);
  DCHECK_LT(0U, size_);
  DCHECK(reference_);
}

DelayedPersistentAllocation::~DelayedPersistentAllocation() = default;

span<uint8_t> DelayedPersistentAllocation::GetUntyped() const {
  // Relaxed operations are acceptable here because it's not protecting the
  // contents of the allocation in any way.
  Reference ref = reference_->load(std::memory_order_acquire);

  // TODO(crbug.com/40064026): Remove this. It is used to investigate unexpected
  // failures and code paths.
  [[maybe_unused]] const bool ref_found = (ref != 0);
  [[maybe_unused]] bool race_detected = false;

  if (!ref) {
    [[maybe_unused]] size_t alloc_size = 0;
    ref = allocator_->Allocate(size_, type_, &alloc_size);
    if (!ref) {
      return span<uint8_t>();
    }

    // Store the new reference in its proper location using compare-and-swap.
    // Use a "strong" exchange to ensure no false-negatives since the operation
    // cannot be retried.
    Reference existing = 0;  // Must be mutable; receives actual value.
    if (!reference_->compare_exchange_strong(existing, ref,
                                             std::memory_order_release,
                                             std::memory_order_relaxed)) {
      // Failure indicates that something else has raced ahead, performed the
      // allocation, and stored its reference. Purge the allocation that was
      // just done and use the other one instead.
      DCHECK_EQ(type_, allocator_->GetType(existing));
      DCHECK_LE(size_, alloc_size);
      allocator_->ChangeType(ref, 0, type_, /*clear=*/false);
      ref = existing;
      race_detected = true;
    }
  }

  // Find the referenced memory and return it as a span if successful.
  uint8_t* mem = allocator_->GetAsArray<uint8_t>(ref, type_, size_);
  if (mem) {
    // This is the success path.
    return UNSAFE_TODO(span(mem + offset_, size_ - offset_));
  }

  // TODO(crbug.com/40064026) Under normal circumstances, this should not be
  // reached. Getting here means the is some corruption or error in the
  // allocator and/or the allocated block.

  // There are many crash reports containing the `kBlockCookieAllocated` magic
  // value in `ref`. This value is used to indicate that a given block in
  // persistent memory was successfully allocated, so it should not appear as a
  // `ref` value. This likely indicates a dereference into a block header.
  // Include some extra crash keys inspect the surrounding values. The value
  // before would likely be the size of the allocated object, and the value
  // after would likely be the type id of the allocated object. If this is, in
  // fact, a valid reference, the value before should contain the
  // `ranges_checksum` and value after should contain the start of
  // `samples_metadata` respectively (see PersistentHistogramData struct). We do
  // some pointer arithmetic here -- it should theoretically be safe, unless
  // something went terribly wrong...
  const bool ref_is_magic_number = (ref == kBlockCookieAllocated);
  SCOPED_CRASH_KEY_STRING32(
      PMA, "ref_value_before",
      ref_is_magic_number
          ? NumberToString(
                (UNSAFE_TODO(reference_ - 1))->load(std::memory_order_relaxed))
          : "N/A");
  SCOPED_CRASH_KEY_STRING32(
      PMA, "ref_value_after",
      ref_is_magic_number
          ? NumberToString(
                (UNSAFE_TODO(reference_ + 1))->load(std::memory_order_relaxed))
          : "N/A");
  SCOPED_CRASH_KEY_BOOL(PMA, "ref_found", ref_found);
  SCOPED_CRASH_KEY_BOOL(PMA, "race_detected", race_detected);

  // The allocator has detected a corrupt/invalid reference. This is not fatal.
  // Capture the current state to a crash dump so the circumstances can be
  // analyzed,
  allocator_->DumpWithoutCrashing(ref,
                                  /*expected_type=*/type_,
                                  /*expected_size=*/size_,
                                  /*dump_block_header=*/true);

  // Caller's must gracefully handle the return of an empty span.
  return span<uint8_t>();
}

}  // namespace base
