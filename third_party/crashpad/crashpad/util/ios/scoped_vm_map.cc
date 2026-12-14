// Copyright 2023 The Crashpad Authors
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

#include "util/ios/scoped_vm_map.h"

#include <TargetConditionals.h>

#include "build/build_config.h"
#include "util/ios/memory_tagging.h"
#include "util/ios/raw_logging.h"
#include "util/ios/scoped_vm_read.h"

namespace crashpad {
namespace internal {

namespace {

#if defined(ARCH_CPU_ARM64) && TARGET_OS_IOS && \
    __has_include(<os/security_config.h>)
// Loads the 4-bit ARM64 MTE physical allocation tag for the 16-byte granule at
// `granule_addr` without performing a tag check. On non-MTE memory, `ldg`
// returns tag 0. Caller must ensure hardware MTE is enabled and `granule_addr`
// is 16-byte aligned and backed by a readable page.
__attribute__((noinline, target("memtag"))) vm_address_t LoadMemoryTag(
    vm_address_t granule_addr) {
  vm_address_t tagged = granule_addr;
  asm volatile("ldg %0, [%0]" : "+r"(tagged) : : "memory");
  return tagged & static_cast<vm_address_t>(kMTETagMask);
}
#else
vm_address_t LoadMemoryTag(vm_address_t /*granule_addr*/) {
  return 0;
}
#endif

}  // namespace

ScopedVMMapInternal::ScopedVMMapInternal()
    : data_(0),
      region_start_(0),
      region_size_(0),
      cur_protection_(VM_PROT_NONE) {}

ScopedVMMapInternal::~ScopedVMMapInternal() {
  Reset();
}

bool ScopedVMMapInternal::Map(const void* data, const size_t data_length) {
  Reset();

  const bool mte_enabled = IsMemoryTaggingEnabled();
  const vm_address_t raw_address = reinterpret_cast<vm_address_t>(data);
  vm_address_t caller_tag = 0;
  vm_address_t data_address = raw_address;
  if (mte_enabled) {
    caller_tag = raw_address & static_cast<vm_address_t>(kMTETagMask);
    data_address = raw_address & ~static_cast<vm_address_t>(kMTETagMask);
    if ((static_cast<uint64_t>(data_address) & kNonMTETopByteMask) != 0) {
      return false;
    }
  }

  vm_address_t page_region_address = trunc_page(data_address);
  vm_size_t region_size =
      round_page(data_address - page_region_address + data_length);
  if (region_size < data_length) {
    CRASHPAD_RAW_LOG("ScopedVMMap data_length overflow");
    return false;
  }

  if (mte_enabled && region_size == 0) {
    region_size = vm_page_size;
  }

  // Since `region_start` is 0, `vm_remap()` will choose an address to which the
  // memory will be mapped and store the mapped address in `region_start` on
  // success.
  vm_address_t region_start = 0;
  vm_prot_t cur_protection = VM_PROT_NONE;
  vm_prot_t max_protection = VM_PROT_NONE;
  kern_return_t kr = vm_remap(mach_task_self(),
                              &region_start,
                              region_size,
                              0,
                              VM_FLAGS_ANYWHERE,
                              mach_task_self(),
                              page_region_address,
                              FALSE,
                              &cur_protection,
                              &max_protection,
                              VM_INHERIT_DEFAULT);
  if (kr != KERN_SUCCESS) {
    // It's expected that this will sometimes fail. Don't log here.
    return false;
  }

  region_start_ = region_start;
  region_size_ = region_size;
  cur_protection_ = cur_protection;

  const vm_address_t mapped_untagged =
      region_start_ + (data_address - page_region_address);

  if (mte_enabled) {
    if ((cur_protection_ & VM_PROT_READ) == 0) {
      Reset();
      return false;
    }

    // Verify each page can be faulted in without `SIGBUS` (e.g. a truncated
    // `mmap` or locked data-protected file) before executing `ldg` or returning
    // a directly-dereferenceable mapping. Remap from `region_start_` rather
    // than `page_region_address` to close any TOCTOU window, using an untagged
    // COW `ScopedUntaggedVMRemap` alias so `vm_read_overwrite()` does not
    // trigger MTE tag checks or copy full pages. Scope `remap` so the temporary
    // COW alias is released before the `ldg` scan.
    {
      ScopedUntaggedVMRemap remap;
      if (!remap.Remap(region_start_, region_size_)) {
        Reset();
        return false;
      }
      const vm_address_t cow_base = remap.region_start();
      for (vm_size_t offset = 0; offset < region_size_;
           offset += vm_page_size) {
        char byte = 0;
        vm_size_t out_size = 0;
        kern_return_t read_kr =
            vm_read_overwrite(mach_task_self(),
                              cow_base + offset,
                              1,
                              reinterpret_cast<vm_address_t>(&byte),
                              &out_size);
        if (read_kr != KERN_SUCCESS || out_size != 1) {
          Reset();
          return false;
        }
      }
    }

    // Verify every 16-byte granule in the mapped range carries `caller_tag`.
    // Under `copy=FALSE`, `vm_remap()` shares the underlying physical MTE tags,
    // so restoring an unverified tag (stale heap tag or non-zero tag on
    // untagged memory) would fault on dereference instead of failing `Map()`.
    // Because other threads are not suspended during a dump, another thread can
    // still retag this memory between the `ldg` check and the caller's read.
    const vm_address_t first_granule = mapped_untagged & ~vm_address_t{0xf};
    const vm_address_t last_granule =
        (mapped_untagged + (data_length > 0 ? data_length - 1 : 0)) &
        ~vm_address_t{0xf};
    const bool hardware_mte = IsHardwareMemoryTaggingEnabled();
    for (vm_address_t granule = first_granule;; granule += 16) {
      const vm_address_t actual_tag = hardware_mte ? LoadMemoryTag(granule) : 0;
      if (actual_tag != caller_tag) {
        Reset();
        return false;
      }
      if (granule == last_granule) {
        break;
      }
    }

    data_ = mapped_untagged | caller_tag;
    return true;
  }

  data_ = mapped_untagged;
  return true;
}

void ScopedVMMapInternal::Reset() {
  if (!region_start_) {
    return;
  }

  kern_return_t kr =
      vm_deallocate(mach_task_self(), region_start_, region_size_);

  if (kr != KERN_SUCCESS) {
    CRASHPAD_RAW_LOG_ERROR(kr, "vm_deallocate");
  }

  data_ = 0;
  region_start_ = 0;
  region_size_ = 0;
  cur_protection_ = VM_PROT_NONE;
}

}  // namespace internal
}  // namespace crashpad
