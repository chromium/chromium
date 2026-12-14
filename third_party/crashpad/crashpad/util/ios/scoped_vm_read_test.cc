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

#include <fcntl.h>
#include <mach-o/dyld_images.h>
#include <string.h>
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

#if defined(__has_feature)
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif
#endif

namespace crashpad {
namespace test {
namespace {

int ExecutableTestFunction() {
  return 42;
}

TEST(ScopedVMReadTest, BasicFunctionality) {
  // bad data or count.
  internal::ScopedVMRead<vm_address_t> vmread_bad;
  EXPECT_FALSE(vmread_bad.Read(nullptr, 100));
  EXPECT_FALSE(vmread_bad.Read(reinterpret_cast<void*>(0x1000), 100));
  vm_address_t invalid_address = 1;
  EXPECT_FALSE(vmread_bad.Read(&invalid_address, 1000000000));
  EXPECT_FALSE(vmread_bad.Read(&invalid_address, -1));

  vm_address_t valid_address = reinterpret_cast<vm_address_t>(this);
  EXPECT_FALSE(vmread_bad.Read(&valid_address, 1000000000));
  EXPECT_FALSE(vmread_bad.Read(&valid_address, -1));
  // array
  constexpr char read_me[] = "read me";
  internal::ScopedVMRead<char> vmread_string;
  ASSERT_TRUE(vmread_string.Read(read_me, strlen(read_me)));
  EXPECT_STREQ(vmread_string.get(), read_me);

  // struct
  timeval time_of_day;
  EXPECT_TRUE(gettimeofday(&time_of_day, nullptr) == 0);
  internal::ScopedVMRead<timeval> vmread_time;
  ASSERT_TRUE(vmread_time.Read(&time_of_day));
  EXPECT_EQ(vmread_time->tv_sec, time_of_day.tv_sec);
  EXPECT_EQ(vmread_time->tv_usec, time_of_day.tv_usec);

  // reset.
  timeval time_of_day2;
  EXPECT_TRUE(gettimeofday(&time_of_day2, nullptr) == 0);
  ASSERT_TRUE(vmread_time.Read(&time_of_day2));
  EXPECT_EQ(vmread_time->tv_sec, time_of_day2.tv_sec);
  EXPECT_EQ(vmread_time->tv_usec, time_of_day2.tv_usec);
}

TEST(ScopedVMReadTest, MissingMiddleVM) {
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

  internal::ScopedVMRead<char> vmread_missing_middle;
  ASSERT_TRUE(vmread_missing_middle.Read(region, region_size));

  // Dealloc middle page.
  vm_page1.release();
  kr = vm_deallocate(mach_task_self(),
                     reinterpret_cast<vm_address_t>(region + page_size),
                     page_size);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_deallocate");

  EXPECT_FALSE(vmread_missing_middle.Read(region, region_size));
  ASSERT_TRUE(vmread_missing_middle.Read(region, page_size));
}

TEST(ScopedVMReadTest, UnreadablePage) {
  vm_address_t region = 0;
  vm_size_t page_size = vm_page_size;
  vm_size_t region_size = page_size * 2;
  kern_return_t kr =
      vm_allocate(mach_task_self(), &region, region_size, VM_FLAGS_ANYWHERE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM vm_owner(region, region_size);

  kr = vm_protect(
      mach_task_self(), region + page_size, page_size, FALSE, VM_PROT_NONE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_protect");

  internal::ScopedVMRead<char> vmread;
  ASSERT_TRUE(vmread.Read(region, page_size));
  EXPECT_NE(vmread.get(), nullptr);

  // Reading an unreadable page must fail and reset any prior mapping.
  EXPECT_FALSE(vmread.Read(region + page_size, 16));
  EXPECT_EQ(vmread.get(), nullptr);

  // Multi-page read with an unreadable trailing page must fail.
  EXPECT_FALSE(vmread.Read(region, region_size));
  EXPECT_EQ(vmread.get(), nullptr);

  // Multi-page read with an unreadable leading page must also fail.
  vm_address_t region_leading_none = 0;
  kr = vm_allocate(
      mach_task_self(), &region_leading_none, region_size, VM_FLAGS_ANYWHERE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM vm_owner_leading(region_leading_none, region_size);

  kr = vm_protect(
      mach_task_self(), region_leading_none, page_size, FALSE, VM_PROT_NONE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_protect");
  EXPECT_FALSE(vmread.Read(region_leading_none, region_size));
  EXPECT_EQ(vmread.get(), nullptr);
}

TEST(ScopedVMReadTest, HeapAndNonCanonicalMemory) {
  // Heap allocations may live on MTE-tagged pages sharing a page with
  // differently-tagged granules.
  auto heap_data = std::make_unique<char[]>(64);
  memset(heap_data.get(), 'H', 64);
  internal::ScopedVMRead<char> vmread;
  ASSERT_TRUE(vmread.Read(heap_data.get(), 64));
  EXPECT_EQ(memcmp(vmread.get(), heap_data.get(), 64), 0);

  // Reading executable (`VM_PROT_READ | VM_PROT_EXECUTE`) `__TEXT` memory must
  // succeed, including via copy-on-write `vm_remap()` under hardware MTE.
  const void* code_ptr = reinterpret_cast<const void*>(&ExecutableTestFunction);
#if defined(__has_feature)
#if __has_feature(ptrauth_calls)
  code_ptr = ptrauth_strip(code_ptr, ptrauth_key_function_pointer);
#endif
#endif
  internal::ScopedVMRead<uint32_t> vmread_code;
  ASSERT_TRUE(vmread_code.Read(code_ptr));
  EXPECT_EQ(*vmread_code.get(), *reinterpret_cast<const uint32_t*>(code_ptr));

  // Reading non-canonical addresses (both inside TBI bits 63 through 60 and
  // outside TBI in bits 55 through 48) must fail cleanly without raising
  // `EXC_ARM_MTE_CANONICAL_FAIL`.
  char stack_data[32];
  memset(stack_data, 'S', sizeof(stack_data));
  vm_address_t non_canonical_tbi =
      reinterpret_cast<vm_address_t>(stack_data) | (0x10ULL << 56);
  EXPECT_FALSE(vmread.Read(non_canonical_tbi, sizeof(stack_data)));
  vm_address_t non_canonical_high =
      reinterpret_cast<vm_address_t>(stack_data) | (1ULL << 55);
  EXPECT_FALSE(vmread.Read(non_canonical_high, sizeof(stack_data)));
}

TEST(ScopedVMReadTest, ForcedVMRemapPath) {
  internal::ScopedForceMemoryTaggingForTesting force_mte;

  // Unreadable single page, trailing unreadable page, and leading unreadable
  // page must all fail and reset any prior mapping.
  vm_address_t region = 0;
  vm_size_t page_size = vm_page_size;
  vm_size_t region_size = page_size * 3;
  kern_return_t kr =
      vm_allocate(mach_task_self(), &region, region_size, VM_FLAGS_ANYWHERE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  // Own each page separately so deallocating the middle page below does not
  // leave a gap inside a single `ScopedMachVM` range.
  base::apple::ScopedMachVM page0_owner(region, page_size);
  base::apple::ScopedMachVM page1_owner(region + page_size, page_size);
  base::apple::ScopedMachVM page2_owner(region + page_size * 2, page_size);

  kr = vm_protect(
      mach_task_self(), region + page_size, page_size, FALSE, VM_PROT_NONE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_protect");

  internal::ScopedVMRead<char> vmread;
  ASSERT_TRUE(vmread.Read(region, page_size));
  EXPECT_NE(vmread.get(), nullptr);
  EXPECT_FALSE(vmread.Read(region + page_size, 16));
  EXPECT_EQ(vmread.get(), nullptr);
  EXPECT_FALSE(vmread.Read(region, page_size * 2));
  EXPECT_EQ(vmread.get(), nullptr);
  EXPECT_FALSE(vmread.Read(region + page_size, page_size * 2));
  EXPECT_EQ(vmread.get(), nullptr);

  // Zero-length page-aligned read validates readability and rejects `nullptr`.
  EXPECT_TRUE(vmread.Read(region, 0));
  EXPECT_NE(vmread.get(), nullptr);
  EXPECT_FALSE(vmread.Read(nullptr, 0));
  EXPECT_EQ(vmread.get(), nullptr);

  // Deallocate the middle page to exercise hole rejection on `vm_remap()`.
  page1_owner.reset();
  EXPECT_FALSE(vmread.Read(region, region_size));
  EXPECT_EQ(vmread.get(), nullptr);

  // Non-zero bits 63 through 60 must be rejected explicitly before
  // `vm_remap()`, while bits 59 through 56 are stripped.
  char stack_data[32];
  memset(stack_data, 'F', sizeof(stack_data));
  vm_address_t base_addr = reinterpret_cast<vm_address_t>(stack_data);
  EXPECT_FALSE(vmread.Read(base_addr | (0x10ULL << 56), sizeof(stack_data)));
  EXPECT_FALSE(vmread.Read(base_addr | (0x80ULL << 56), sizeof(stack_data)));
  EXPECT_FALSE(vmread.Read(base_addr | (1ULL << 55), sizeof(stack_data)));
  ASSERT_TRUE(vmread.Read(base_addr | (0x5ULL << 56), sizeof(stack_data)));
  EXPECT_EQ(memcmp(vmread.get(), stack_data, sizeof(stack_data)), 0);

  // Reading `dyld_all_image_infos` and executable `__TEXT` memory must succeed
  // through the `vm_remap()` path.
  task_dyld_info_data_t dyld_info;
  mach_msg_type_number_t count = TASK_DYLD_INFO_COUNT;
  kr = task_info(mach_task_self(),
                 TASK_DYLD_INFO,
                 reinterpret_cast<task_info_t>(&dyld_info),
                 &count);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "task_info");
  internal::ScopedVMRead<dyld_all_image_infos> image_infos;
  ASSERT_TRUE(image_infos.Read(dyld_info.all_image_info_addr));
  EXPECT_GT(image_infos->infoArrayCount, 0u);

  const void* code_ptr = reinterpret_cast<const void*>(&ExecutableTestFunction);
#if defined(__has_feature)
#if __has_feature(ptrauth_calls)
  code_ptr = ptrauth_strip(code_ptr, ptrauth_key_function_pointer);
#endif
#endif
  internal::ScopedVMRead<uint32_t> vmread_code;
  ASSERT_TRUE(vmread_code.Read(code_ptr));
  EXPECT_EQ(*vmread_code.get(), *reinterpret_cast<const uint32_t*>(code_ptr));
}

TEST(ScopedVMReadTest, TruncatedMmap) {
  ScopedTempDir mmap_dir;
  base::FilePath mmap_file = mmap_dir.path().Append("truncated_file");
  base::ScopedFD fd(HANDLE_EINTR(
      open(mmap_file.value().c_str(), O_RDWR | O_CREAT | O_TRUNC, 0600)));
  ASSERT_GE(fd.get(), 0) << ErrnoMessage("open");

  const size_t page_size = vm_page_size;
  ASSERT_EQ(HANDLE_EINTR(ftruncate(fd.get(), page_size)), 0)
      << ErrnoMessage("ftruncate grow");
  void* mapped = mmap(nullptr, page_size, PROT_READ, MAP_SHARED, fd.get(), 0);
  ASSERT_NE(mapped, MAP_FAILED) << ErrnoMessage("mmap");

  // Truncating the backing file to 0 makes paging in the mapping fail with
  // `SIGBUS` on direct userspace access. `ScopedVMRead` must fail cleanly on
  // both the default path and the `vm_remap` + `vm_read` path.
  ASSERT_EQ(HANDLE_EINTR(ftruncate(fd.get(), 0)), 0)
      << ErrnoMessage("ftruncate shrink");

  internal::ScopedVMRead<char> vmread;
  EXPECT_FALSE(vmread.Read(mapped, 16));
  EXPECT_EQ(vmread.get(), nullptr);

  {
    internal::ScopedForceMemoryTaggingForTesting force_mte;
    EXPECT_FALSE(vmread.Read(mapped, 16));
    EXPECT_EQ(vmread.get(), nullptr);
  }

  EXPECT_EQ(munmap(mapped, page_size), 0) << ErrnoMessage("munmap");
}

TEST(ScopedVMReadTest, TaggedMemory) {
#if !defined(ARCH_CPU_ARM64) || !defined(VM_FLAGS_MTE)
  GTEST_SKIP() << "Hardware MTE requires ARM64 and VM_FLAGS_MTE";
#else
  if (!internal::IsMemoryTaggingEnabled()) {
    GTEST_SKIP() << "Hardware MTE is not enabled in this process";
  }

  vm_address_t mte_region = 0;
  vm_size_t page_size = vm_page_size;
  vm_size_t region_size = page_size * 4;
  kern_return_t kr = vm_allocate(mach_task_self(),
                                 &mte_region,
                                 region_size,
                                 VM_FLAGS_ANYWHERE | VM_FLAGS_MTE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM vm_owner(mte_region, region_size);

  // Granule 0 keeps tag 0, granule 1 gets tag 5, and pages 2 through 4 get
  // distinct tags to exercise mixed tags within a page, across a page
  // boundary, and across > 2 pages (`vm_read()`'s lazy-copy path).
  memset(reinterpret_cast<void*>(mte_region), 'A', 16);
  vm_address_t tagged_granule_1 = (mte_region + 16) | (0x5ULL << 56);
  SetMemoryTagForTesting(tagged_granule_1);
  memset(reinterpret_cast<void*>(tagged_granule_1), 'B', 16);

  vm_address_t tagged_page_2 = (mte_region + page_size) | (0x9ULL << 56);
  SetMemoryTagForTesting(tagged_page_2);
  memset(reinterpret_cast<void*>(tagged_page_2), 'C', 16);

  vm_address_t tagged_page_3 = (mte_region + page_size * 2) | (0xbULL << 56);
  SetMemoryTagForTesting(tagged_page_3);
  memset(reinterpret_cast<void*>(tagged_page_3), 'D', 16);

  vm_address_t tagged_page_4 = (mte_region + page_size * 3) | (0xdULL << 56);
  SetMemoryTagForTesting(tagged_page_4);
  memset(reinterpret_cast<void*>(tagged_page_4), 'E', 16);

  internal::ScopedVMRead<char> vmread;

  // Reading across granules with different MTE tags must succeed.
  ASSERT_TRUE(vmread.Read(mte_region, 32));
  EXPECT_EQ(vmread.get()[0], 'A');
  EXPECT_EQ(vmread.get()[15], 'A');
  EXPECT_EQ(vmread.get()[16], 'B');
  EXPECT_EQ(vmread.get()[31], 'B');

  // Reading through a matching tag, tag 0, or a mismatched non-zero tag must
  // all succeed without faulting.
  ASSERT_TRUE(vmread.Read(tagged_granule_1, 16));
  EXPECT_EQ(vmread.get()[0], 'B');
  ASSERT_TRUE(vmread.Read(mte_region + 16, 16));
  EXPECT_EQ(vmread.get()[0], 'B');
  ASSERT_TRUE(vmread.Read(mte_region | (0x9ULL << 56), 16));
  EXPECT_EQ(vmread.get()[0], 'A');

  // Multi-page read spanning all 4 differently-tagged MTE pages exercises
  // `vm_read()`'s lazy-copy path (> 2 pages) through the untagged alias.
  ASSERT_TRUE(vmread.Read(mte_region, page_size * 3 + 16));
  EXPECT_EQ(vmread.get()[0], 'A');
  EXPECT_EQ(vmread.get()[16], 'B');
  EXPECT_EQ(vmread.get()[page_size], 'C');
  EXPECT_EQ(vmread.get()[page_size * 2], 'D');
  EXPECT_EQ(vmread.get()[page_size * 3], 'E');
#endif
}

}  // namespace
}  // namespace test
}  // namespace crashpad
