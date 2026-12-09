// Copyright 2021 The Crashpad Authors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "util/ios/scoped_vm_read.h"

#include "util/ios/memory_tagging.h"
#include "util/ios/raw_logging.h"

namespace crashpad {
namespace internal {

ScopedUntaggedVMRemap::ScopedUntaggedVMRemap()
    : data_(0), region_start_(0), region_size_(0) {}

ScopedUntaggedVMRemap::~ScopedUntaggedVMRemap() {
  Reset();
}

bool ScopedUntaggedVMRemap::Remap(const void* data, const size_t data_length) {
  Reset();

  vm_address_t data_address = reinterpret_cast<vm_address_t>(data) &
                              ~static_cast<vm_address_t>(kMTETagMask);
  if ((static_cast<uint64_t>(data_address) & kNonMTETopByteMask) != 0) {
    return false;
  }

  vm_address_t page_region_address = trunc_page(data_address);
  vm_size_t page_region_size =
      round_page(data_address - page_region_address + data_length);
  if (page_region_size < data_length) {
    CRASHPAD_RAW_LOG("ScopedUntaggedVMRemap data_length overflow");
    return false;
  }

  // Ensure a zero-length read of a page-aligned address still validates and
  // maps one page instead of passing size 0 to
  // `mach_make_memory_entry_64()`.
  vm_size_t read_size = page_region_size > 0 ? page_region_size : vm_page_size;

  // Under hardware MTE on iOS, `vm_read()` and `vm_read_overwrite()` raise
  // synchronous `EXC_ARM_MTE_TAGCHECK_FAIL` when reading across differently
  // tagged granules and `EXC_ARM_MTE_CANONICAL_FAIL` for non-canonical
  // addresses. `mach_make_memory_entry_64(..., VM_PROT_READ | MAP_MEM_VM_COPY)`
  // plus `vm_map(..., copy=TRUE)` creates an untagged copy-on-write alias
  // without performing MTE tag checks, validates `VM_PROT_READ`, cleanly
  // returns a Mach error for unmapped or non-canonical addresses, and avoids
  // the permanent `VM_PROT_NONE` tombstone leaks on executable and dyld-ro
  // pages that `vm_remap(..., copy=TRUE)` leaves behind.
  // `com.apple.security.hardened-process.containment.vm.cow-defeatured` is not
  // supported and hits `EXC_GUARD` (https://crbug.com/594528593).
  memory_object_size_t entry_size = read_size;
  mach_port_t mem_entry = MACH_PORT_NULL;
  kern_return_t kr = mach_make_memory_entry_64(mach_task_self(),
                                               &entry_size,
                                               page_region_address,
                                               VM_PROT_READ | MAP_MEM_VM_COPY,
                                               &mem_entry,
                                               MACH_PORT_NULL);
  if (kr != KERN_SUCCESS) {
    // It's expected that this will sometimes fail. Don't log here.
    return false;
  }
  if (entry_size < read_size) {
    mach_port_deallocate(mach_task_self(), mem_entry);
    return false;
  }

  vm_address_t region_start = 0;
  kr = vm_map(mach_task_self(),
              &region_start,
              read_size,
              0,
              VM_FLAGS_ANYWHERE,
              mem_entry,
              0,
              TRUE,
              VM_PROT_READ,
              VM_PROT_READ,
              VM_INHERIT_NONE);
  mach_port_deallocate(mach_task_self(), mem_entry);
  if (kr != KERN_SUCCESS) {
    // It's expected that this will sometimes fail. Don't log here.
    return false;
  }

  region_start_ = region_start;
  region_size_ = read_size;
  data_ = region_start_ + (data_address - page_region_address);
  return true;
}

void ScopedUntaggedVMRemap::Reset() {
  if (!region_start_) {
    return;
  }
  kern_return_t kr =
      vm_deallocate(mach_task_self(), region_start_, region_size_);
  if (kr != KERN_SUCCESS) {
    CRASHPAD_RAW_LOG_ERROR(kr, "vm_deallocate");
  }
  region_start_ = 0;
  region_size_ = 0;
  data_ = 0;
}

ScopedVMReadInternal::ScopedVMReadInternal()
    : data_(0), region_start_(0), region_size_(0) {}

ScopedVMReadInternal::~ScopedVMReadInternal() {
  Reset();
}

bool ScopedVMReadInternal::Read(const void* data, const size_t data_length) {
  Reset();

  if (IsMemoryTaggingEnabled()) {
    // Create an untagged copy-on-write alias first, then copy via `vm_read()`
    // so page-in failures (such as a truncated `mmap` or locked data-protected
    // file) return a Mach error instead of faulting when callers dereference
    // the returned buffer.
    ScopedUntaggedVMRemap remap;
    if (!remap.Remap(data, data_length)) {
      return false;
    }

    vm_address_t region_start = 0;
    mach_msg_type_number_t region_size = 0;
    kern_return_t kr = vm_read(mach_task_self(),
                               remap.region_start(),
                               remap.region_size(),
                               &region_start,
                               &region_size);
    if (kr != KERN_SUCCESS) {
      // It's expected that this will sometimes fail. Don't log here.
      return false;
    }

    region_start_ = region_start;
    region_size_ = region_size;
    data_ = region_start_ + (remap.data() - remap.region_start());
    return true;
  }

  vm_address_t data_address = reinterpret_cast<vm_address_t>(data);
  vm_address_t page_region_address = trunc_page(data_address);
  vm_size_t page_region_size =
      round_page(data_address - page_region_address + data_length);
  if (page_region_size < data_length) {
    CRASHPAD_RAW_LOG("ScopedVMRead data_length overflow");
    return false;
  }

  vm_address_t region_start = 0;
  mach_msg_type_number_t region_size = 0;
  kern_return_t kr = vm_read(mach_task_self(),
                             page_region_address,
                             page_region_size,
                             &region_start,
                             &region_size);

  if (kr != KERN_SUCCESS) {
    // It's expected that this will sometimes fail. Don't log here.
    return false;
  }

  region_start_ = region_start;
  region_size_ = region_size;
  data_ = region_start_ + (data_address - page_region_address);
  return true;
}

void ScopedVMReadInternal::Reset() {
  if (!region_start_) {
    return;
  }
  kern_return_t kr =
      vm_deallocate(mach_task_self(), region_start_, region_size_);
  if (kr != KERN_SUCCESS) {
    CRASHPAD_RAW_LOG_ERROR(kr, "vm_deallocate");
  }
  region_start_ = 0;
  region_size_ = 0;
  data_ = 0;
}

}  // namespace internal
}  // namespace crashpad
