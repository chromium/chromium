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

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>

#include <memory>

#include "base/apple/scoped_mach_vm.h"
#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#include "build/build_config.h"
#include "gtest/gtest.h"
#include "test/errors.h"
#include "test/ios/memory_tagging_test_util.h"
#include "test/mac/mach_errors.h"
#include "test/scoped_temp_dir.h"
#include "util/ios/memory_tagging.h"

namespace crashpad {
namespace test {
namespace {

TEST(ScopedVMMapTest, BasicFunctionality) {
  // bad data or count.
  internal::ScopedVMMap<vm_address_t> vmmap_bad;
  EXPECT_FALSE(vmmap_bad.Map(nullptr, 100));
  EXPECT_FALSE(vmmap_bad.Map(reinterpret_cast<void*>(0x1000), 100));
  vm_address_t invalid_address = 1;
  EXPECT_FALSE(vmmap_bad.Map(&invalid_address, 1000000000));
  EXPECT_FALSE(vmmap_bad.Map(&invalid_address, -1));

  vm_address_t valid_address = reinterpret_cast<vm_address_t>(this);
  EXPECT_FALSE(vmmap_bad.Map(&valid_address, 1000000000));
  EXPECT_FALSE(vmmap_bad.Map(&valid_address, -1));

  // array
  static constexpr char map_me[] = "map me";
  internal::ScopedVMMap<char> vmmap_string;
  ASSERT_TRUE(vmmap_string.Map(map_me, strlen(map_me)));
  EXPECT_STREQ(vmmap_string.get(), map_me);
  EXPECT_TRUE(vmmap_string.CurrentProtection() & VM_PROT_READ);

  // struct
  timeval time_of_day;
  EXPECT_TRUE(gettimeofday(&time_of_day, nullptr) == 0);
  internal::ScopedVMMap<timeval> vmmap_time;
  ASSERT_TRUE(vmmap_time.Map(&time_of_day));
  constexpr vm_prot_t kReadWrite = VM_PROT_READ | VM_PROT_WRITE;
  EXPECT_EQ(vmmap_time.CurrentProtection() & kReadWrite, kReadWrite);
  EXPECT_EQ(vmmap_time->tv_sec, time_of_day.tv_sec);
  EXPECT_EQ(vmmap_time->tv_usec, time_of_day.tv_usec);

  // reset.
  timeval time_of_day2;
  EXPECT_TRUE(gettimeofday(&time_of_day2, nullptr) == 0);
  ASSERT_TRUE(vmmap_time.Map(&time_of_day2));
  EXPECT_EQ(vmmap_time.CurrentProtection() & kReadWrite, kReadWrite);
  EXPECT_EQ(vmmap_time->tv_sec, time_of_day2.tv_sec);
  EXPECT_EQ(vmmap_time->tv_usec, time_of_day2.tv_usec);
}

TEST(ScopedVMMapTest, MissingMiddleVM) {
  char* region;
  vm_size_t page_size = getpagesize();
  vm_size_t region_size = page_size * 3;
  kern_return_t kr = vm_allocate(mach_task_self(),
                                 reinterpret_cast<vm_address_t*>(&region),
                                 region_size,
                                 VM_FLAGS_ANYWHERE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");

  base::apple::ScopedMachVM vm_page0(reinterpret_cast<vm_address_t>(region),
                                     page_size);
  base::apple::ScopedMachVM vm_page1(
      reinterpret_cast<vm_address_t>(region + page_size), page_size);
  base::apple::ScopedMachVM vm_page2(
      reinterpret_cast<vm_address_t>(region + page_size * 2), page_size);

  internal::ScopedVMMap<char> vmmap_missing_middle;
  ASSERT_TRUE(vmmap_missing_middle.Map(region, region_size));

  // Dealloc middle page.
  vm_page1.release();
  kr = vm_deallocate(mach_task_self(),
                     reinterpret_cast<vm_address_t>(region + page_size),
                     page_size);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_deallocate");

  EXPECT_FALSE(vmmap_missing_middle.Map(region, region_size));
  ASSERT_TRUE(vmmap_missing_middle.Map(region, page_size));
}

TEST(ScopedVMMapTest, ForcedMTEValidationAndTruncatedMmap) {
  internal::ScopedForceMemoryTaggingForTesting force_mte;

  // Normal static and stack addresses (untagged) must map and write through.
  static uint32_t static_value = 0x11223344u;
  static_value = 0x11223344u;
  internal::ScopedVMMap<uint32_t> vmmap;
  ASSERT_TRUE(vmmap.Map(&static_value));
  EXPECT_EQ(*vmmap.get(), 0x11223344u);
  *vmmap.get() = 0x55667788u;
  EXPECT_EQ(static_value, 0x55667788u);

  uint32_t stack_value = 0x12345678u;
  ASSERT_TRUE(vmmap.Map(&stack_value));
  EXPECT_EQ(*vmmap.get(), 0x12345678u);
  *vmmap.get() = 0x87654321u;
  EXPECT_EQ(stack_value, 0x87654321u);

  // Non-canonical top-byte bits (63..60) and bit 55 must fail cleanly and reset
  // prior state.
  vm_address_t base_addr = reinterpret_cast<vm_address_t>(&stack_value);
  EXPECT_FALSE(vmmap.Map(base_addr | (0x10ULL << 56)));
  EXPECT_EQ(vmmap.get(), nullptr);
  EXPECT_EQ(vmmap.CurrentProtection(), VM_PROT_NONE);

  ASSERT_TRUE(vmmap.Map(&stack_value));
  EXPECT_FALSE(vmmap.Map(base_addr | (1ULL << 55)));
  EXPECT_EQ(vmmap.get(), nullptr);
  EXPECT_EQ(vmmap.CurrentProtection(), VM_PROT_NONE);

  // A mismatched MTE tag must fail cleanly rather than returning a pointer with
  // a mismatched tag.
  ASSERT_TRUE(vmmap.Map(&stack_value));
  EXPECT_FALSE(vmmap.Map(base_addr ^ (0x1ULL << 56)));
  EXPECT_EQ(vmmap.get(), nullptr);
  EXPECT_EQ(vmmap.CurrentProtection(), VM_PROT_NONE);

  // Zero-length map on a page-aligned address validates one page under MTE;
  // zero-length map of `nullptr` must fail cleanly.
  vm_address_t aligned_region = 0;
  vm_size_t page_size = vm_page_size;
  kern_return_t kr = vm_allocate(
      mach_task_self(), &aligned_region, page_size, VM_FLAGS_ANYWHERE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM aligned_owner(aligned_region, page_size);
  internal::ScopedVMMap<char> vmmap_zero;
  EXPECT_TRUE(vmmap_zero.Map(aligned_region, 0));
  EXPECT_FALSE(vmmap_zero.Map(nullptr, 0));
  EXPECT_EQ(vmmap_zero.get(), nullptr);

  // Unreadable `VM_PROT_NONE` and write-only `VM_PROT_WRITE` pages must fail
  // cleanly before `ldg`.
  vm_address_t region = 0;
  kr = vm_allocate(mach_task_self(), &region, page_size, VM_FLAGS_ANYWHERE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM vm_owner(region, page_size);

  kr = vm_protect(mach_task_self(), region, page_size, FALSE, VM_PROT_NONE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_protect");
  EXPECT_FALSE(vmmap.Map(region));
  EXPECT_EQ(vmmap.get(), nullptr);

  kr = vm_protect(mach_task_self(), region, page_size, FALSE, VM_PROT_WRITE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_protect");
  EXPECT_FALSE(vmmap.Map(region));
  EXPECT_EQ(vmmap.get(), nullptr);

  // Truncated `mmap` page must fail cleanly without raising `SIGBUS`.
  ScopedTempDir mmap_dir;
  base::FilePath mmap_file = mmap_dir.path().Append("truncated_file");
  base::ScopedFD fd(HANDLE_EINTR(
      open(mmap_file.value().c_str(), O_RDWR | O_CREAT | O_TRUNC, 0600)));
  ASSERT_GE(fd.get(), 0) << ErrnoMessage("open");
  ASSERT_EQ(HANDLE_EINTR(ftruncate(fd.get(), page_size)), 0)
      << ErrnoMessage("ftruncate grow");
  void* mapped =
      mmap(nullptr, page_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd.get(), 0);
  ASSERT_NE(mapped, MAP_FAILED) << ErrnoMessage("mmap");
  ASSERT_EQ(HANDLE_EINTR(ftruncate(fd.get(), 0)), 0)
      << ErrnoMessage("ftruncate shrink");

  EXPECT_FALSE(vmmap.Map(mapped));
  EXPECT_EQ(vmmap.get(), nullptr);
  EXPECT_EQ(munmap(mapped, page_size), 0) << ErrnoMessage("munmap");
}

TEST(ScopedVMMapTest, TaggedMemory) {
#if !defined(ARCH_CPU_ARM64) || !defined(VM_FLAGS_MTE)
  GTEST_SKIP() << "Hardware MTE requires ARM64 and VM_FLAGS_MTE";
#else
  if (!internal::IsHardwareMemoryTaggingEnabled()) {
    GTEST_SKIP() << "Hardware MTE is not enabled in this process";
  }

  internal::ScopedVMMap<uint32_t> vmmap;

  // Static (`__DATA`) and stack memory are untagged: tag 0 succeeds, non-zero
  // tag fails cleanly.
  static uint32_t static_value = 0xaaaa1111u;
  static_value = 0xaaaa1111u;
  ASSERT_TRUE(vmmap.Map(&static_value));
  EXPECT_EQ(reinterpret_cast<vm_address_t>(vmmap.get()) & internal::kMTETagMask,
            0u);
  EXPECT_EQ(*vmmap.get(), 0xaaaa1111u);
  *vmmap.get() = 0xbbbb2222u;
  EXPECT_EQ(static_value, 0xbbbb2222u);
  EXPECT_FALSE(vmmap.Map(reinterpret_cast<vm_address_t>(&static_value) |
                         (0x5ULL << 56)));

  uint32_t stack_value = 0xcccc3333u;
  ASSERT_TRUE(vmmap.Map(&stack_value));
  *vmmap.get() = 0xdddd4444u;
  EXPECT_EQ(stack_value, 0xdddd4444u);
  EXPECT_FALSE(
      vmmap.Map(reinterpret_cast<vm_address_t>(&stack_value) ^ (0x1ULL << 56)));

  // Heap allocation (MTE-tagged under checked-allocations): original pointer
  // succeeds and writes through; flipped tag fails cleanly without faulting.
  auto heap_value = std::make_unique<uint32_t>(0x12345678u);
  ASSERT_TRUE(vmmap.Map(heap_value.get()));
  EXPECT_EQ(*vmmap.get(), 0x12345678u);
  *vmmap.get() = 0x87654321u;
  EXPECT_EQ(*heap_value, 0x87654321u);

  const vm_address_t heap_raw =
      reinterpret_cast<vm_address_t>(heap_value.get());
  const vm_address_t heap_tag = heap_raw & internal::kMTETagMask;
  const vm_address_t wrong_heap_tag = ((heap_tag >> 56) ^ 0x1ULL) << 56;
  EXPECT_FALSE(vmmap.Map((heap_raw & ~internal::kMTETagMask) | wrong_heap_tag));
  EXPECT_EQ(vmmap.get(), nullptr);

  // Explicit `VM_FLAGS_MTE` allocation with controlled granule tags.
  vm_address_t mte_region = 0;
  vm_size_t page_size = vm_page_size;
  kern_return_t kr = vm_allocate(mach_task_self(),
                                 &mte_region,
                                 page_size,
                                 VM_FLAGS_ANYWHERE | VM_FLAGS_MTE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM vm_owner(mte_region, page_size);

  // Granules 1 and 2 get tag 5; granule 3 gets tag 7.
  vm_address_t g1 = (mte_region + 16) | (0x5ULL << 56);
  vm_address_t g2 = (mte_region + 32) | (0x5ULL << 56);
  vm_address_t g3 = (mte_region + 48) | (0x7ULL << 56);
  SetMemoryTagForTesting(g1);
  SetMemoryTagForTesting(g2);
  SetMemoryTagForTesting(g3);

  auto* original_ptr = reinterpret_cast<uint32_t*>(g1);
  *original_ptr = 0x5a5a1234u;

  // Matching tag succeeds and mutates live memory.
  ASSERT_TRUE(vmmap.Map(original_ptr));
  EXPECT_EQ(reinterpret_cast<vm_address_t>(vmmap.get()) & internal::kMTETagMask,
            0x5ULL << 56);
  EXPECT_EQ(*vmmap.get(), 0x5a5a1234u);
  *vmmap.get() = 0x77778888u;
  EXPECT_EQ(*original_ptr, 0x77778888u);

  // Unaligned range spanning two granules with the same tag succeeds.
  internal::ScopedVMMap<char> vmmap_bytes;
  ASSERT_TRUE(vmmap_bytes.Map(g1 + 12, 16));
  EXPECT_EQ(
      reinterpret_cast<vm_address_t>(vmmap_bytes.get()) & internal::kMTETagMask,
      0x5ULL << 56);

  // Stale tag (3) and untagged (0) pointers to a tag-5 granule fail cleanly.
  EXPECT_FALSE(vmmap.Map((mte_region + 16) | (0x3ULL << 56)));
  EXPECT_EQ(vmmap.get(), nullptr);
  EXPECT_FALSE(vmmap.Map(mte_region + 16));
  EXPECT_EQ(vmmap.get(), nullptr);

  // Range crossing from tag-5 granule into tag-7 granule fails cleanly.
  EXPECT_FALSE(vmmap_bytes.Map(g2, 24));
  EXPECT_EQ(vmmap_bytes.get(), nullptr);

  // Non-canonical bits 63..60 fail cleanly even with a matching MTE tag.
  EXPECT_FALSE(vmmap.Map(g1 | (0x10ULL << 56)));
  EXPECT_EQ(vmmap.get(), nullptr);

  // `VM_PROT_NONE` on an MTE page fails cleanly without faulting.
  kr = vm_protect(mach_task_self(), mte_region, page_size, FALSE, VM_PROT_NONE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_protect");
  EXPECT_FALSE(vmmap.Map(g1));
  EXPECT_EQ(vmmap.get(), nullptr);

  // Cross-page MTE range: matching tags across the page boundary succeed;
  // mismatched tag on the second page fails cleanly.
  vm_address_t two_page_mte = 0;
  kr = vm_allocate(mach_task_self(),
                   &two_page_mte,
                   page_size * 2,
                   VM_FLAGS_ANYWHERE | VM_FLAGS_MTE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM two_page_owner(two_page_mte, page_size * 2);

  vm_address_t p0_last = (two_page_mte + page_size - 16) | (0x5ULL << 56);
  vm_address_t p1_first = (two_page_mte + page_size) | (0x5ULL << 56);
  SetMemoryTagForTesting(p0_last);
  SetMemoryTagForTesting(p1_first);
  ASSERT_TRUE(vmmap_bytes.Map(p0_last + 8, 16));
  EXPECT_EQ(
      reinterpret_cast<vm_address_t>(vmmap_bytes.get()) & internal::kMTETagMask,
      0x5ULL << 56);

  SetMemoryTagForTesting((two_page_mte + page_size) | (0x7ULL << 56));
  EXPECT_FALSE(vmmap_bytes.Map(p0_last + 8, 16));
  EXPECT_EQ(vmmap_bytes.get(), nullptr);
#endif
}

}  // namespace
}  // namespace test
}  // namespace crashpad
