// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ipcz/block_allocator_pool.h"

#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "third_party/abseil-cpp/absl/synchronization/mutex.h"

namespace ipcz {

BlockAllocatorPool::BlockAllocatorPool() = default;

BlockAllocatorPool::~BlockAllocatorPool() = default;

size_t BlockAllocatorPool::GetCapacity() {
  absl::MutexLock lock(&mutex_);
  return capacity_;
}

bool BlockAllocatorPool::Add(BufferId buffer_id,
                             absl::Span<uint8_t> buffer_memory,
                             const BlockAllocator& allocator) {
  absl::MutexLock lock(&mutex_);
  Entry* previous_tail = nullptr;
  Entry* new_entry;
  if (!entries_.empty()) {
    previous_tail = &entries_.back();
  }

  capacity_ += allocator.capacity() * allocator.block_size();
  entries_.emplace_back(buffer_id, buffer_memory, allocator);

  new_entry = &entries_.back();
  auto [it, inserted] = entry_map_.insert({buffer_id, new_entry});
  if (!inserted) {
    entries_.pop_back();
    return false;
  }

  // Keep the list circular so that Allocate() can wrap around to older
  // entries, whose blocks may have been freed since they last filled up. This
  // must be set before `new_entry` is published below.
  new_entry->next.store(&entries_.front(), std::memory_order_relaxed);
  if (previous_tail) {
    // Publishes `new_entry`. Balanced by the load-acquire of `next` in
    // Allocate().
    previous_tail->next.store(new_entry, std::memory_order_release);
  } else {
    // Publishes `new_entry`. Balanced by the load-acquire of `active_entry_` in
    // Allocate().
    active_entry_.store(new_entry, std::memory_order_release);
  }

  return true;
}

Fragment BlockAllocatorPool::Allocate() {
  // For the fast common case, we always start by trying to reuse the most
  // recently used allocator. This load-acquire is balanced by a store-release
  // below (via compare_exchange_weak) and in Add() above.
  Entry* entry = active_entry_.load(std::memory_order_acquire);
  if (!entry) {
    return {};
  }

  Entry* starting_entry = entry;
  do {
    const BlockAllocator& allocator = entry->allocator;
    void* block = allocator.Allocate();
    if (block) {
      // Success! Compute a FragmentDescriptor based on the block address and
      // the mapped region's location.
      const size_t offset =
          (static_cast<uint8_t*>(block) - entry->buffer_memory.data());
      if (entry->buffer_memory.size() - allocator.block_size() < offset) {
        // Allocator did something bad and this span would fall outside of the
        // mapped region's bounds.
        DLOG(ERROR) << "Invalid address from BlockAllocator.";
        return {};
      }

      if (entry != starting_entry) {
        // Attempt to update the active entry to reflect our success. Since this
        // is only meant as a helpful hint for future allocations, we don't
        // really care whether it succeeds.
        active_entry_.compare_exchange_weak(starting_entry, entry,
                                            std::memory_order_release,
                                            std::memory_order_relaxed);
      }

      FragmentDescriptor descriptor(
          entry->buffer_id, base::checked_cast<uint32_t>(offset),
          base::checked_cast<uint32_t>(allocator.block_size()));
      return Fragment::FromDescriptorUnsafe(descriptor, block);
    }

    // Try the next entry. No lock is needed: every entry reachable via `next`
    // was published by a store-release in Add() before it could be reached, and
    // linked entries are never removed.
    entry = entry->next.load(std::memory_order_acquire);
  } while (entry && entry != starting_entry);

  return {};
}

bool BlockAllocatorPool::Free(const Fragment& fragment) {
  Entry* entry;
  {
    absl::MutexLock lock(&mutex_);
    auto it = entry_map_.find(fragment.buffer_id());
    if (it == entry_map_.end()) {
      DLOG(ERROR) << "Invalid Free() call on BlockAllocatorPool";
      return false;
    }

    entry = it->second;
  }

  return entry->allocator.Free(fragment.address());
}

BlockAllocatorPool::Entry::Entry(BufferId buffer_id,
                                 absl::Span<uint8_t> buffer_memory,
                                 const BlockAllocator& allocator)
    : buffer_id(buffer_id),
      buffer_memory(buffer_memory),
      allocator(allocator) {}

BlockAllocatorPool::Entry::~Entry() = default;

}  // namespace ipcz
