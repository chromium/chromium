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

#include "util/ios/ios_intermediate_dump_writer.h"

#include <fcntl.h>
#include <mach/mach.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <memory>

#include "base/apple/scoped_mach_vm.h"
#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#include "build/build_config.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/errors.h"
#include "test/ios/memory_tagging_test_util.h"
#include "test/mac/mach_errors.h"
#include "test/scoped_temp_dir.h"
#include "util/file/file_io.h"
#include "util/ios/memory_tagging.h"

namespace crashpad {
namespace test {
namespace {

using Key = internal::IntermediateDumpKey;
using internal::IOSIntermediateDumpWriter;

class IOSIntermediateDumpWriterTest : public testing::Test {
 protected:
  // testing::Test:

  void SetUp() override {
    path_ = temp_dir_.path().Append("dump_file");
    writer_ = std::make_unique<IOSIntermediateDumpWriter>();
  }

  void TearDown() override {
    EXPECT_TRUE(writer_->Close());
    writer_.reset();
    if (!IsSkipped()) {
      EXPECT_EQ(unlink(path_.value().c_str()), 0) << ErrnoMessage("unlink");
    }
  }

  const base::FilePath& path() const { return path_; }

  std::unique_ptr<IOSIntermediateDumpWriter> writer_;

 private:
  ScopedTempDir temp_dir_;
  base::FilePath path_;
};

TEST_F(IOSIntermediateDumpWriterTest, Close) {
  EXPECT_TRUE(writer_->Open(path()));
  EXPECT_TRUE(writer_->Close());

  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  ASSERT_EQ(contents, "");
}

TEST_F(IOSIntermediateDumpWriterTest, ScopedArray) {
  EXPECT_TRUE(writer_->Open(path()));
  {
    IOSIntermediateDumpWriter::ScopedRootMap rootMap(writer_.get());
    IOSIntermediateDumpWriter::ScopedArray threadArray(writer_.get(),
                                                       Key::kThreads);
    IOSIntermediateDumpWriter::ScopedArrayMap threadMap(writer_.get());
  }
  EXPECT_TRUE(writer_->Close());

  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  std::string result("\6\x3p\x17\1\2\4\a", 8);
  ASSERT_EQ(contents, result);
}

TEST_F(IOSIntermediateDumpWriterTest, ScopedMap) {
  EXPECT_TRUE(writer_->Open(path()));
  {
    IOSIntermediateDumpWriter::ScopedRootMap rootMap(writer_.get());
    IOSIntermediateDumpWriter::ScopedMap map(writer_.get(),
                                             Key::kMachException);
  }
  EXPECT_TRUE(writer_->Close());

  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  std::string result("\6\1\xe8\3\2\a", 6);
  ASSERT_EQ(contents, result);
}

TEST_F(IOSIntermediateDumpWriterTest, Property) {
  EXPECT_TRUE(writer_->Open(path()));
  EXPECT_TRUE(writer_->AddProperty(Key::kVersion, "version", 7));
  EXPECT_TRUE(writer_->Close());

  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  std::string result("\5\1\0\a\0\0\0\0\0\0\0version", 18);
  ASSERT_EQ(contents, result);
}

TEST_F(IOSIntermediateDumpWriterTest, PropertyString) {
  EXPECT_TRUE(writer_->Open(path()));
  EXPECT_TRUE(writer_->AddPropertyCString(Key::kVersion, 64, "version"));
  EXPECT_TRUE(writer_->Close());

  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  std::string result("\5\1\0\a\0\0\0\0\0\0\0version", 18);
  ASSERT_EQ(contents, result);
}

TEST_F(IOSIntermediateDumpWriterTest, PropertyStringShort) {
  EXPECT_TRUE(writer_->Open(path()));
  EXPECT_FALSE(
      writer_->AddPropertyCString(Key::kVersion, 7, "versionnnnnnnnnnnn"));
}

TEST_F(IOSIntermediateDumpWriterTest, PropertyStringLong) {
  EXPECT_TRUE(writer_->Open(path()));

  char* bad_string = nullptr;
  EXPECT_FALSE(writer_->AddPropertyCString(Key::kVersion, 1025, bad_string));
}

TEST_F(IOSIntermediateDumpWriterTest, MissingPropertyString) {
  char* region;
  vm_size_t page_size = getpagesize();
  vm_size_t region_size = page_size * 2;
  ASSERT_EQ(vm_allocate(mach_task_self(),
                        reinterpret_cast<vm_address_t*>(&region),
                        region_size,
                        VM_FLAGS_ANYWHERE),
            0);
  base::apple::ScopedMachVM vm_page0(reinterpret_cast<vm_address_t>(region),
                                     page_size);
  base::apple::ScopedMachVM vm_page1(
      reinterpret_cast<vm_address_t>(region + page_size), page_size);

  // Fill first page with 'A' and second with 'B'.
  memset(region, 'A', page_size);
  memset(region + page_size, 'B', page_size);

  // Drop a NUL 10 bytes from the end of the first page and into the second
  // page.
  region[page_size - 10] = '\0';
  region[page_size + 10] = '\0';

  // Read a string that spans two pages.
  EXPECT_TRUE(writer_->Open(path()));
  EXPECT_TRUE(
      writer_->AddPropertyCString(Key::kVersion, 64, region + page_size - 5));
  EXPECT_TRUE(writer_->Close());
  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  std::string result("\x5\x1\0\xF\0\0\0\0\0\0\0AAAAABBBBBBBBBB", 26);
  ASSERT_EQ(contents, result);

  // Dealloc second page.
  vm_page1.release();
  ASSERT_EQ(vm_deallocate(mach_task_self(),
                          reinterpret_cast<vm_address_t>(region + page_size),
                          page_size),
            0);

  // Reading the same string should fail when the next page is dealloc-ed.
  EXPECT_FALSE(
      writer_->AddPropertyCString(Key::kVersion, 64, region + page_size - 5));

  // Ensure we can read the first string without loading the second page.
  EXPECT_TRUE(writer_->Open(path()));
  EXPECT_TRUE(
      writer_->AddPropertyCString(Key::kVersion, 64, region + page_size - 20));
  EXPECT_TRUE(writer_->Close());
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  result.assign("\x5\x1\0\n\0\0\0\0\0\0\0AAAAAAAAAA", 21);
  ASSERT_EQ(contents, result);
}

TEST_F(IOSIntermediateDumpWriterTest, BadProperty) {
  EXPECT_TRUE(writer_->Open(path()));
  ASSERT_FALSE(writer_->AddProperty(Key::kVersion, "version", -1));
  EXPECT_TRUE(writer_->Close());
}

TEST_F(IOSIntermediateDumpWriterTest, ZeroLengthProperty) {
  ASSERT_TRUE(writer_->Open(path()));

  // Zero-length properties (including `nullptr`) must succeed without invoking
  // VM reads or passing `nullptr` to `memcpy()` in `BufferedWrite()`.
  const char stack_data[4] = {'a', 'b', 'c', 'd'};
  EXPECT_TRUE(writer_->AddPropertyBytes(Key::kVersion, nullptr, 0));
  EXPECT_TRUE(writer_->AddPropertyBytes(Key::kVersion, stack_data, 0));
  EXPECT_TRUE(writer_->Close());

  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  std::string expected;
  expected.append("\x5\x1\0\0\0\0\0\0\0\0\0", 11);
  expected.append("\x5\x1\0\0\0\0\0\0\0\0\0", 11);
  EXPECT_EQ(contents, expected);
}

TEST_F(IOSIntermediateDumpWriterTest, PropertyWithHeapAndNonCanonicalMemory) {
  ASSERT_TRUE(writer_->Open(path()));

  // Reading a heap C-string scans past the allocation up to `max_length` or
  // page end; under hardware MTE this must not fault on adjacent slots with
  // different tags.
  auto heap_string = std::make_unique<std::string>("tagged_string");
  EXPECT_TRUE(
      writer_->AddPropertyCString(Key::kVersion, 64, heap_string->c_str()));

  // Non-canonical addresses must fail cleanly without raising
  // `EXC_ARM_MTE_CANONICAL_FAIL`.
  char stack_data[32];
  memset(stack_data, 'Z', sizeof(stack_data));
  const void* non_canonical_tbi = reinterpret_cast<const void*>(
      reinterpret_cast<vm_address_t>(stack_data) | (0x10ULL << 56));
  EXPECT_FALSE(writer_->AddPropertyBytes(Key::kVersion, non_canonical_tbi, 16));
  EXPECT_FALSE(writer_->AddPropertyCString(
      Key::kVersion, 32, static_cast<const char*>(non_canonical_tbi)));

  const void* non_canonical_high = reinterpret_cast<const void*>(
      reinterpret_cast<vm_address_t>(stack_data) | (1ULL << 55));
  EXPECT_FALSE(
      writer_->AddPropertyBytes(Key::kVersion, non_canonical_high, 16));
  EXPECT_FALSE(writer_->AddPropertyCString(
      Key::kVersion, 32, static_cast<const char*>(non_canonical_high)));

  EXPECT_TRUE(writer_->Close());
  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  std::string expected;
  expected.append("\x5\x1\0\x0d\0\0\0\0\0\0\0tagged_string", 24);
  EXPECT_EQ(contents, expected);
}

TEST_F(IOSIntermediateDumpWriterTest, TruncatedMmapAndForcedVMRemap) {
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
  // `SIGBUS` on direct userspace access. Both `AddPropertyBytes()` and
  // `AddPropertyCString()` must fail gracefully without faulting.
  ASSERT_EQ(HANDLE_EINTR(ftruncate(fd.get(), 0)), 0)
      << ErrnoMessage("ftruncate shrink");

  ASSERT_TRUE(writer_->Open(path()));
  EXPECT_FALSE(writer_->AddPropertyBytes(Key::kVersion, mapped, 16));
  EXPECT_FALSE(writer_->AddPropertyCString(
      Key::kVersion, 32, static_cast<const char*>(mapped)));

  // Exercise the same truncated `mmap` and normal small/C-string reads through
  // the forced `vm_remap()` + `vm_read_overwrite()` path on non-MTE devices.
  {
    internal::ScopedForceMemoryTaggingForTesting force_mte;
    EXPECT_FALSE(writer_->AddPropertyBytes(Key::kVersion, mapped, 16));
    EXPECT_FALSE(writer_->AddPropertyCString(
        Key::kVersion, 32, static_cast<const char*>(mapped)));

    const char sample[] = "forced_mte";
    EXPECT_TRUE(writer_->AddPropertyBytes(Key::kVersion, sample, 10));
    EXPECT_TRUE(writer_->AddPropertyCString(Key::kVersion, 32, sample));
  }

  EXPECT_EQ(munmap(mapped, page_size), 0) << ErrnoMessage("munmap");
  EXPECT_TRUE(writer_->Close());

  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));
  std::string expected;
  expected.append("\x5\x1\0\x0a\0\0\0\0\0\0\0forced_mte", 21);
  expected.append("\x5\x1\0\x0a\0\0\0\0\0\0\0forced_mte", 21);
  EXPECT_EQ(contents, expected);
}

TEST_F(IOSIntermediateDumpWriterTest, PropertyWithTaggedMemory) {
#if !defined(ARCH_CPU_ARM64) || !defined(VM_FLAGS_MTE)
  GTEST_SKIP() << "Hardware MTE requires ARM64 and VM_FLAGS_MTE";
#else
  if (!internal::IsMemoryTaggingEnabled()) {
    GTEST_SKIP() << "Hardware MTE is not enabled in this process";
  }

  ASSERT_TRUE(writer_->Open(path()));

  vm_address_t mte_region = 0;
  vm_size_t page_size = vm_page_size;
  vm_size_t region_size = page_size * 2;
  kern_return_t kr = vm_allocate(mach_task_self(),
                                 &mte_region,
                                 region_size,
                                 VM_FLAGS_ANYWHERE | VM_FLAGS_MTE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM vm_owner(mte_region, region_size);

  // Write a string spanning differently-tagged granules on page 0.
  vm_address_t g0 = mte_region | (0x3ULL << 56);
  vm_address_t g1 = (mte_region + 16) | (0x7ULL << 56);
  SetMemoryTagForTesting(g0);
  SetMemoryTagForTesting(g1);
  memcpy(reinterpret_cast<void*>(g0), "0123456789abcdef", 16);
  memcpy(reinterpret_cast<void*>(g1), "HELLO\0", 6);

  // Write a C-string spanning the page boundary with different MTE tags.
  vm_address_t cross_p0 = (mte_region + page_size - 16) | (0x4ULL << 56);
  vm_address_t cross_p1 = (mte_region + page_size) | (0x6ULL << 56);
  SetMemoryTagForTesting(cross_p0);
  SetMemoryTagForTesting(cross_p1);
  memcpy(reinterpret_cast<void*>(cross_p0 + 8), "PAGEONE_", 8);
  memcpy(reinterpret_cast<void*>(cross_p1), "PAGETWO\0", 8);

  // Small-size `AddPropertyBytes` (<= 512) and `AddPropertyCString` (both
  // single-page and cross-page) must succeed across differently-tagged
  // granules and mismatched pointer tags.
  EXPECT_TRUE(writer_->AddPropertyBytes(
      Key::kVersion, reinterpret_cast<void*>(g0), 21));
  EXPECT_TRUE(writer_->AddPropertyBytes(
      Key::kVersion, reinterpret_cast<void*>(mte_region | (0x9ULL << 56)), 21));
  EXPECT_TRUE(writer_->AddPropertyCString(
      Key::kVersion, 64, reinterpret_cast<const char*>(g0)));
  EXPECT_TRUE(writer_->AddPropertyCString(
      Key::kVersion, 64, reinterpret_cast<const char*>(cross_p0 + 8)));
  EXPECT_TRUE(
      writer_->AddPropertyBytes(Key::kVersion, reinterpret_cast<void*>(g0), 0));

  EXPECT_TRUE(writer_->Close());
  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));

  std::string expected;
  expected.append(
      "\x5\x1\0\x15\0\0\0\0\0\0\0"
      "0123456789abcdefHELLO",
      32);
  expected.append(
      "\x5\x1\0\x15\0\0\0\0\0\0\0"
      "0123456789abcdefHELLO",
      32);
  expected.append(
      "\x5\x1\0\x15\0\0\0\0\0\0\0"
      "0123456789abcdefHELLO",
      32);
  expected.append("\x5\x1\0\x0f\0\0\0\0\0\0\0PAGEONE_PAGETWO", 26);
  expected.append("\x5\x1\0\0\0\0\0\0\0\0\0", 11);
  EXPECT_EQ(contents, expected);
#endif
}

TEST_F(IOSIntermediateDumpWriterTest, PropertyCStringTruncated) {
  ASSERT_TRUE(writer_->Open(path()));

  // Short NUL-terminated string, empty string, and zero max_length.
  EXPECT_TRUE(
      writer_->AddPropertyCStringTruncated(Key::kVersion, 64, "short_msg"));
  EXPECT_TRUE(writer_->AddPropertyCStringTruncated(Key::kVersion, 64, ""));
  EXPECT_TRUE(writer_->AddPropertyCStringTruncated(Key::kVersion, 0, nullptr));

  // String longer than `max_length` (including at the 4096-byte cap) must
  // truncate cleanly rather than failing, while `max_length == 4097` fails.
  std::string long_msg(4200, 'X');
  EXPECT_TRUE(
      writer_->AddPropertyCStringTruncated(Key::kVersion, 7, long_msg.c_str()));
  EXPECT_TRUE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 4096, long_msg.c_str()));
  EXPECT_FALSE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 4097, long_msg.c_str()));

  // Invalid / non-canonical pointers must fail cleanly without faulting.
  char stack_data[32] = "hello";
  const char* non_canonical_tbi = reinterpret_cast<const char*>(
      reinterpret_cast<vm_address_t>(stack_data) | (0x10ULL << 56));
  const char* non_canonical_high = reinterpret_cast<const char*>(
      reinterpret_cast<vm_address_t>(stack_data) | (1ULL << 55));
  EXPECT_FALSE(
      writer_->AddPropertyCStringTruncated(Key::kVersion, 64, nullptr));
  EXPECT_FALSE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 64, non_canonical_tbi));
  EXPECT_FALSE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 64, non_canonical_high));

  // Allocate two contiguous pages to test both cross-page readable reads and
  // guard-page boundaries.
  char* region = nullptr;
  const vm_size_t page_size = getpagesize();
  ASSERT_EQ(vm_allocate(mach_task_self(),
                        reinterpret_cast<vm_address_t*>(&region),
                        page_size * 2,
                        VM_FLAGS_ANYWHERE),
            KERN_SUCCESS);
  base::apple::ScopedMachVM vm_region(reinterpret_cast<vm_address_t>(region),
                                      page_size * 2);
  memset(region, 'A', page_size);
  memset(region + page_size, 'B', page_size);
  region[page_size + 4] = '\0';

  // String crossing from page 0 into readable page 1: both NUL-terminated and
  // truncated mid-page-1, under default and forced-MTE paths.
  EXPECT_TRUE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 64, region + page_size - 5));
  EXPECT_TRUE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 8, region + page_size - 5));
  {
    internal::ScopedForceMemoryTaggingForTesting force_mte;
    EXPECT_TRUE(writer_->AddPropertyCStringTruncated(
        Key::kVersion, 8, region + page_size - 5));
  }

  // Protect page 1 with `VM_PROT_NONE` so the address range stays reserved and
  // cannot be reallocated by another thread or VM remap.
  ASSERT_EQ(vm_protect(mach_task_self(),
                       reinterpret_cast<vm_address_t>(region + page_size),
                       page_size,
                       FALSE,
                       VM_PROT_NONE),
            KERN_SUCCESS);
  region[page_size - 10] = '\0';

  // Unreadable first page fails cleanly without faulting.
  EXPECT_FALSE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 64, region + page_size));
  // Unreadable second page with bytes already read from page 0 truncates to the
  // readable prefix.
  EXPECT_TRUE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 64, region + page_size - 5));
  // A NUL byte on page 0 terminates without touching the guard page.
  EXPECT_TRUE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 64, region + page_size - 20));
  // Exact truncation at the end of a readable page must not touch the next
  // guard page.
  EXPECT_TRUE(writer_->AddPropertyCStringTruncated(
      Key::kVersion, 5, region + page_size - 5));

  // Exercise the forced MTE remap path on non-MTE devices as well.
  {
    internal::ScopedForceMemoryTaggingForTesting force_mte;
    EXPECT_FALSE(writer_->AddPropertyCStringTruncated(
        Key::kVersion, 64, non_canonical_tbi));
    EXPECT_FALSE(writer_->AddPropertyCStringTruncated(
        Key::kVersion, 64, region + page_size));
    EXPECT_TRUE(writer_->AddPropertyCStringTruncated(
        Key::kVersion, 64, region + page_size - 5));
    EXPECT_TRUE(writer_->AddPropertyCStringTruncated(
        Key::kVersion, 5, region + page_size - 5));
  }

  EXPECT_TRUE(writer_->Close());

  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));

  auto append_prop = [](std::string* out, const std::string& val) {
    uint8_t cmd = 0x5;
    uint16_t key = 0x1;
    uint64_t len = val.size();
    out->append(reinterpret_cast<const char*>(&cmd), sizeof(cmd));
    out->append(reinterpret_cast<const char*>(&key), sizeof(key));
    out->append(reinterpret_cast<const char*>(&len), sizeof(len));
    out->append(val);
  };
  std::string expected;
  append_prop(&expected, "short_msg");
  append_prop(&expected, "");
  append_prop(&expected, "");
  append_prop(&expected, std::string(7, 'X'));
  append_prop(&expected, std::string(4096, 'X'));
  append_prop(&expected, "AAAAABBBB");
  append_prop(&expected, "AAAAABBB");
  append_prop(&expected, "AAAAABBB");
  append_prop(&expected, std::string(5, 'A'));
  append_prop(&expected, std::string(10, 'A'));
  append_prop(&expected, std::string(5, 'A'));
  append_prop(&expected, std::string(5, 'A'));
  append_prop(&expected, std::string(5, 'A'));
  EXPECT_EQ(contents, expected);
}

TEST_F(IOSIntermediateDumpWriterTest,
       PropertyCStringTruncatedWithTaggedMemory) {
#if !defined(ARCH_CPU_ARM64) || !defined(VM_FLAGS_MTE)
  GTEST_SKIP() << "Hardware MTE requires ARM64 and VM_FLAGS_MTE";
#else
  if (!internal::IsHardwareMemoryTaggingEnabled()) {
    GTEST_SKIP() << "Hardware MTE is not enabled in this process";
  }

  ASSERT_TRUE(writer_->Open(path()));

  vm_address_t mte_region = 0;
  const vm_size_t page_size = vm_page_size;
  kern_return_t kr = vm_allocate(mach_task_self(),
                                 &mte_region,
                                 page_size,
                                 VM_FLAGS_ANYWHERE | VM_FLAGS_MTE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM vm_owner(mte_region, page_size);

  vm_address_t g0 = mte_region | (0x3ULL << 56);
  vm_address_t g1 = (mte_region + 16) | (0x7ULL << 56);
  SetMemoryTagForTesting(g0);
  SetMemoryTagForTesting(g1);
  memcpy(reinterpret_cast<void*>(g0), "0123456789abcdef", 16);
  memcpy(reinterpret_cast<void*>(g1), "WORLD\0", 6);

  // Mismatched tag (0x9) spanning differently-tagged granules (0x3 -> 0x7),
  // both NUL-terminated and truncated mid-string.
  const char* mismatched =
      reinterpret_cast<const char*>(mte_region | (0x9ULL << 56));
  EXPECT_TRUE(
      writer_->AddPropertyCStringTruncated(Key::kVersion, 4096, mismatched));
  EXPECT_TRUE(
      writer_->AddPropertyCStringTruncated(Key::kVersion, 18, mismatched));

  EXPECT_TRUE(writer_->Close());
  std::string contents;
  ASSERT_TRUE(LoggingReadEntireFile(path(), &contents));

  std::string expected;
  expected.append(
      "\x5\x1\0\x15\0\0\0\0\0\0\0"
      "0123456789abcdefWORLD",
      32);
  expected.append(
      "\x5\x1\0\x12\0\0\0\0\0\0\0"
      "0123456789abcdefWO",
      29);
  EXPECT_EQ(contents, expected);
#endif
}

}  // namespace
}  // namespace test
}  // namespace crashpad
