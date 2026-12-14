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

#include "client/ios_handler/in_process_intermediate_dump_handler.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>

#include <atomic>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include "base/apple/scoped_mach_vm.h"
#include "base/files/file_path.h"
#include "build/build_config.h"
#include "client/annotation.h"
#include "client/annotation_list.h"
#include "client/crashpad_info.h"
#include "client/length_delimited_ring_buffer.h"
#include "client/ring_buffer_annotation.h"
#include "client/simple_string_dictionary.h"
#include "gtest/gtest.h"
#include "minidump/minidump_file_writer.h"
#include "snapshot/ios/process_snapshot_ios_intermediate_dump.h"
#include "snapshot/minidump/process_snapshot_minidump.h"
#include "test/ios/memory_tagging_test_util.h"
#include "test/mac/mach_errors.h"
#include "test/scoped_set_thread_name.h"
#include "test/scoped_temp_dir.h"
#include "test/test_paths.h"
#include "util/file/filesystem.h"
#include "util/ios/memory_tagging.h"
#include "util/misc/capture_context.h"
#include "util/misc/uuid.h"

namespace crashpad {
namespace test {

class InProcessIntermediateDumpHandlerTestPeer {
 public:
  static void WriteModuleInfoAtAddress(
      internal::IOSIntermediateDumpWriter* writer,
      uint64_t address,
      bool is_dyld) {
    internal::InProcessIntermediateDumpHandler::WriteModuleInfoAtAddress(
        writer, address, is_dyld);
  }
};

namespace {

using internal::InProcessIntermediateDumpHandler;

class ReadToString : public crashpad::MemorySnapshot::Delegate {
 public:
  std::string result;

  bool MemorySnapshotDelegateRead(void* data, size_t size) override {
    result = std::string(reinterpret_cast<const char*>(data), size);
    return true;
  }
};

class ScopedExtraRanges {
 public:
  explicit ScopedExtraRanges(SimpleAddressRangeBag* bag) {
    CrashpadInfo::GetCrashpadInfo()->set_extra_memory_ranges(bag);
  }

  ScopedExtraRanges(const ScopedExtraRanges&) = delete;
  ScopedExtraRanges& operator=(const ScopedExtraRanges&) = delete;

  ~ScopedExtraRanges() {
    CrashpadInfo::GetCrashpadInfo()->set_extra_memory_ranges(nullptr);
  }
};

class InProcessIntermediateDumpHandlerTest : public testing::Test {
 protected:
  // testing::Test:

  void SetUp() override {
    path_ = temp_dir_.path().Append("dump_file");
    writer_ = std::make_unique<internal::IOSIntermediateDumpWriter>();
    EXPECT_TRUE(writer_->Open(path_));
    ASSERT_TRUE(IsRegularFile(path_));
  }

  void TearDown() override {
    EXPECT_TRUE(writer_->Close());
    writer_.reset();
    if (IsSkipped()) {
      EXPECT_TRUE(LoggingRemoveFile(path_));
    }
    EXPECT_FALSE(IsRegularFile(path_));
  }

  void WriteReportAndCloseWriter() {
    {
      internal::IOSIntermediateDumpWriter::ScopedRootMap rootMap(writer_.get());
      InProcessIntermediateDumpHandler::WriteHeader(writer_.get());
      InProcessIntermediateDumpHandler::WriteProcessInfo(
          writer_.get(), {{"before_dump", "pre"}});
      InProcessIntermediateDumpHandler::WriteSystemInfo(
          writer_.get(), system_data_, ClockMonotonicNanoseconds());
      InProcessIntermediateDumpHandler::WriteThreadInfo(writer_.get(), 0, 0);
      InProcessIntermediateDumpHandler::WriteModuleInfo(writer_.get());
    }
    EXPECT_TRUE(writer_->Close());
  }

  void WriteMachException() {
    crashpad::NativeCPUContext cpu_context;
    crashpad::CaptureContext(&cpu_context);
    const mach_exception_data_type_t code[2] = {};
    static constexpr int kSimulatedException = -1;
    InProcessIntermediateDumpHandler::WriteExceptionFromMachException(
        writer_.get(),
        MACH_EXCEPTION_CODES,
        mach_thread_self(),
        kSimulatedException,
        code,
        std::size(code),
        MACHINE_THREAD_STATE,
        reinterpret_cast<ConstThreadState>(&cpu_context),
        MACHINE_THREAD_STATE_COUNT);
  }

  const auto& path() const { return path_; }
  auto writer() const { return writer_.get(); }
  const auto& system_data() const { return system_data_; }

#if TARGET_OS_SIMULATOR
  // macOS 14.0 is 23A344, macOS 13.6.5 is 22G621, so if the first two
  // characters in the kern.osversion are > 22, this build will reproduce the
  // simulator bug in crbug.com/328282286
  // This now reproduces on macOS 15.4 24E248 as well for iOS17 simulators.
  bool HasMacOSBrokeDYLDTaskInfo() {
    if (__builtin_available(iOS 18, *)) {
      return false;
    }
    if (std::stoi(system_data_.Build().substr(0, 2)) >= 24) {
      return true;
    }
    if (__builtin_available(iOS 17, *)) {
      return false;
    }
    return std::stoi(system_data_.Build().substr(0, 2)) > 22;
  }
#endif

 private:
  std::unique_ptr<internal::IOSIntermediateDumpWriter> writer_;
  internal::IOSSystemDataCollector system_data_;
  ScopedTempDir temp_dir_;
  base::FilePath path_;
};

TEST_F(InProcessIntermediateDumpHandlerTest, TestSystem) {
  WriteReportAndCloseWriter();
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));

  // Snpahot
  const SystemSnapshot* system = process_snapshot.System();
  ASSERT_NE(system, nullptr);
#if defined(ARCH_CPU_X86_64)
  EXPECT_EQ(system->GetCPUArchitecture(), kCPUArchitectureX86_64);
#elif defined(ARCH_CPU_ARM64)
  EXPECT_EQ(system->GetCPUArchitecture(), kCPUArchitectureARM64);
#else
#error Port to your CPU architecture
#endif
#if TARGET_OS_SIMULATOR
  EXPECT_EQ(system->MachineDescription().substr(0, 13),
            std::string("iOS Simulator"));
#elif TARGET_OS_IPHONE
  utsname uts;
  ASSERT_EQ(uname(&uts), 0);
  EXPECT_STREQ(system->MachineDescription().c_str(), uts.machine);
#endif

  EXPECT_EQ(system->GetOperatingSystem(), SystemSnapshot::kOperatingSystemIOS);
}

TEST_F(InProcessIntermediateDumpHandlerTest, TestAnnotations) {
#if TARGET_OS_SIMULATOR
  // This test will fail on <iOS17 simulators when running on macOS >=14.3 or
  // <iOS18 simulators when running on macOS >=15.4 due to a bug in Simulator.
  // crbug.com/328282286
  if (HasMacOSBrokeDYLDTaskInfo()) {
    // For TearDown.
    ASSERT_TRUE(LoggingRemoveFile(path()));
    return;
  }
#endif
  // This is “leaked” to crashpad_info.
  crashpad::SimpleStringDictionary* simple_annotations =
      new crashpad::SimpleStringDictionary();
  simple_annotations->SetKeyValue("#TEST# pad", "break");
  simple_annotations->SetKeyValue("#TEST# key", "value");
  simple_annotations->SetKeyValue("#TEST# pad", "crash");
  simple_annotations->SetKeyValue("#TEST# x", "y");
  simple_annotations->SetKeyValue("#TEST# longer", "shorter");
  simple_annotations->SetKeyValue("#TEST# empty_value", "");

  crashpad::CrashpadInfo* crashpad_info =
      crashpad::CrashpadInfo::GetCrashpadInfo();

  crashpad_info->set_simple_annotations(simple_annotations);

  crashpad::AnnotationList::Register();  // This is “leaked” to crashpad_info.

  static crashpad::StringAnnotation<32> test_annotation_one{"#TEST# one"};
  static crashpad::StringAnnotation<32> test_annotation_two{"#TEST# two"};
  static crashpad::StringAnnotation<32> test_annotation_three{
      "#TEST# same-name"};
  static crashpad::StringAnnotation<32> test_annotation_four{
      "#TEST# same-name"};

  test_annotation_one.Set("moocow");
  test_annotation_two.Set("this will be cleared");
  test_annotation_three.Set("same-name 3");
  test_annotation_four.Set("same-name 4");
  test_annotation_two.Clear();

  WriteReportAndCloseWriter();
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(
      path(), {{"after_dump", "post"}}));

  auto process_map = process_snapshot.AnnotationsSimpleMap();
  EXPECT_EQ(process_map.size(), 3u);
  EXPECT_EQ(process_map["before_dump"], "pre");
  EXPECT_EQ(process_map["after_dump"], "post");
  EXPECT_TRUE(process_map.find("crashpad_uptime_ns") != process_map.end());

  std::map<std::string, std::string> all_annotations_simple_map;
  std::vector<AnnotationSnapshot> all_annotations;
  for (const auto* module : process_snapshot.Modules()) {
    std::map<std::string, std::string> module_annotations_simple_map =
        module->AnnotationsSimpleMap();
    all_annotations_simple_map.insert(module_annotations_simple_map.begin(),
                                      module_annotations_simple_map.end());

    std::vector<AnnotationSnapshot> annotations = module->AnnotationObjects();
    all_annotations.insert(
        all_annotations.end(), annotations.begin(), annotations.end());
  }

  EXPECT_EQ(all_annotations_simple_map.size(), 5u);
  EXPECT_EQ(all_annotations_simple_map["#TEST# pad"], "crash");
  EXPECT_EQ(all_annotations_simple_map["#TEST# key"], "value");
  EXPECT_EQ(all_annotations_simple_map["#TEST# x"], "y");
  EXPECT_EQ(all_annotations_simple_map["#TEST# longer"], "shorter");
  EXPECT_EQ(all_annotations_simple_map["#TEST# empty_value"], "");

  bool saw_same_name_3 = false, saw_same_name_4 = false;
  for (const auto& annotation : all_annotations) {
    EXPECT_EQ(annotation.type,
              static_cast<uint16_t>(Annotation::Type::kString));
    std::string value(reinterpret_cast<const char*>(annotation.value.data()),
                      annotation.value.size());
    if (annotation.name == "#TEST# one") {
      EXPECT_EQ(value, "moocow");
    } else if (annotation.name == "#TEST# same-name") {
      if (value == "same-name 3") {
        EXPECT_FALSE(saw_same_name_3);
        saw_same_name_3 = true;
      } else if (value == "same-name 4") {
        EXPECT_FALSE(saw_same_name_4);
        saw_same_name_4 = true;
      } else {
        ADD_FAILURE() << "unexpected annotation value " << value;
      }
    } else {
      ADD_FAILURE() << "unexpected annotation " << annotation.name;
    }
  }
}

TEST_F(InProcessIntermediateDumpHandlerTest, TestExtraMemoryRanges) {
#if TARGET_OS_SIMULATOR
  // This test will fail on <iOS17 simulators when running on macOS >=14.3 or
  // <iOS18 simulators when running on macOS >=15.4 due to a bug in Simulator.
  // crbug.com/328282286
  if (HasMacOSBrokeDYLDTaskInfo()) {
    // For TearDown.
    ASSERT_TRUE(LoggingRemoveFile(path()));
    return;
  }
#endif

  // Put the string on the heap so the memory doesn't coalesce with the stack.
  std::unique_ptr<std::string> someExtraMemoryString(
      new std::string("extra memory range"));
  uint64_t expected_address =
      reinterpret_cast<uint64_t>(someExtraMemoryString->c_str());
  if (internal::IsMemoryTaggingEnabled()) {
    expected_address &= ~internal::kMTETagMask;
  }
  crashpad::SimpleAddressRangeBag ios_extra_ranges;
  ios_extra_ranges.Insert(const_cast<char*>(someExtraMemoryString->c_str()),
                          18);
  {
    ScopedExtraRanges scoped_ranges(&ios_extra_ranges);
    WriteReportAndCloseWriter();
  }
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
  ASSERT_EQ(process_snapshot.ExtraMemory().size(), 1LU);
  auto memory = process_snapshot.ExtraMemory()[0];
  EXPECT_EQ(memory->Address(), expected_address);
  EXPECT_EQ(memory->Size(), 18LU);
  ReadToString delegate;
  ASSERT_TRUE(memory->Read(&delegate));
  EXPECT_EQ(delegate.result, someExtraMemoryString->c_str());

  StringFile string_file;
  MinidumpFileWriter minidump_file_writer;
  minidump_file_writer.InitializeFromSnapshot(&process_snapshot);
  ASSERT_TRUE(minidump_file_writer.WriteEverything(&string_file));

  ProcessSnapshotMinidump process_snapshot_minidump;
  EXPECT_TRUE(process_snapshot_minidump.Initialize(&string_file));
  bool found = false;
  for (auto minidump_memory : process_snapshot_minidump.ExtraMemory()) {
    if (minidump_memory->Address() == expected_address &&
        minidump_memory->Size() == 18LU) {
      found = true;
      break;
    }
  }
  EXPECT_TRUE(found);
}

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestIntermediateDumpExtraMemoryRanges) {
#if TARGET_OS_SIMULATOR
  // This test will fail on <iOS17 simulators when running on macOS >=14.3 or
  // <iOS18 simulators when running on macOS >=15.4 due to a bug in Simulator.
  // crbug.com/328282286
  if (HasMacOSBrokeDYLDTaskInfo()) {
    // For TearDown.
    ASSERT_TRUE(LoggingRemoveFile(path()));
    return;
  }
#endif

  // Put the string on the heap so the memory doesn't coalesce with the stack.
  std::unique_ptr<std::string> someExtraMemoryString(
      new std::string("extra memory range"));
  crashpad::SimpleAddressRangeBag* ios_extra_ranges =
      new crashpad::SimpleAddressRangeBag();
  crashpad::CrashpadInfo::GetCrashpadInfo()
      ->set_intermediate_dump_extra_memory_ranges(ios_extra_ranges);
  ios_extra_ranges->Insert((void*)someExtraMemoryString->c_str(), 18);
  WriteReportAndCloseWriter();
  crashpad::CrashpadInfo::GetCrashpadInfo()
      ->set_intermediate_dump_extra_memory_ranges(nullptr);
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
  ASSERT_EQ(process_snapshot.IntermediateDumpExtraMemory().size(), 1LU);
  auto memory = process_snapshot.IntermediateDumpExtraMemory()[0];
  EXPECT_EQ(memory->Address(),
            reinterpret_cast<uint64_t>(someExtraMemoryString->c_str()));
  EXPECT_EQ(memory->Size(), 18LU);
  ReadToString delegate;
  ASSERT_TRUE(memory->Read(&delegate));
  EXPECT_EQ(delegate.result, someExtraMemoryString->c_str());

  StringFile string_file;
  MinidumpFileWriter minidump_file_writer;
  minidump_file_writer.InitializeFromSnapshot(&process_snapshot);
  ASSERT_TRUE(minidump_file_writer.WriteEverything(&string_file));

  ProcessSnapshotMinidump process_snapshot_minidump;
  EXPECT_TRUE(process_snapshot_minidump.Initialize(&string_file));
  for (auto minidump_memory : process_snapshot_minidump.ExtraMemory()) {
    EXPECT_FALSE(
        minidump_memory->Address() ==
            reinterpret_cast<uint64_t>(someExtraMemoryString->c_str()) &&
        minidump_memory->Size() == 18LU);
  }
}

TEST_F(InProcessIntermediateDumpHandlerTest, TestThreads) {
  const ScopedSetThreadName scoped_set_thread_name("TestThreads");

  WriteReportAndCloseWriter();
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));

  const auto& threads = process_snapshot.Threads();
  ASSERT_GT(threads.size(), 0u);

  thread_identifier_info identifier_info;
  mach_msg_type_number_t count = THREAD_IDENTIFIER_INFO_COUNT;
  ASSERT_EQ(thread_info(mach_thread_self(),
                        THREAD_IDENTIFIER_INFO,
                        reinterpret_cast<thread_info_t>(&identifier_info),
                        &count),
            0);
  EXPECT_EQ(threads[0]->ThreadID(), identifier_info.thread_id);
  EXPECT_EQ(threads[0]->ThreadName(), "TestThreads");
}

TEST_F(InProcessIntermediateDumpHandlerTest, TestProcess) {
  WriteReportAndCloseWriter();
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
  EXPECT_EQ(process_snapshot.ProcessID(), getpid());
}

TEST_F(InProcessIntermediateDumpHandlerTest, TestMachException) {
  WriteReportAndCloseWriter();
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
}

TEST_F(InProcessIntermediateDumpHandlerTest, TestSignalException) {
  WriteReportAndCloseWriter();
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
}

TEST_F(InProcessIntermediateDumpHandlerTest, TestNSException) {
  WriteReportAndCloseWriter();
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
}

}  // namespace

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestCaptureMemoryPointedToByThreadState) {
  char test_buffer[1024];
  memset(test_buffer, 'A', sizeof(test_buffer));
  test_buffer[128] = 'B';

  // Use a std::atomic and a std::thread to simulate an arbitrary thread with a
  // known register state.
  std::atomic<bool> wait_for_main_thread(true);
  std::atomic<bool> thread_started(false);

  std::string thread_name("CaptureMemoryThread");
  std::thread t([&]() {
    pthread_setname_np(thread_name.c_str());
    void* ptr = test_buffer + 128;
    // Force the compiler to store our pointer in a designated register rather
    // than on the stack
#if defined(ARCH_CPU_ARM64)
    register void* reg_ptr asm("x20") = ptr;
#elif defined(ARCH_CPU_X86_64)
    register void* reg_ptr asm("r12") = ptr;
#endif
    thread_started = true;
    while (wait_for_main_thread.load(std::memory_order_relaxed)) {
      // Dummy operation to prevent the optimizer from discarding our register
      // assignment.
      asm volatile("" : : "r"(reg_ptr));
    }
  });

  while (!thread_started.load(std::memory_order_relaxed)) {
    std::this_thread::yield();
  }

  WriteReportAndCloseWriter();

  wait_for_main_thread = false;
  t.join();

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));

  bool found_our_buffer = false;
  for (const auto* thread : process_snapshot.Threads()) {
    if (thread->ThreadName() == thread_name) {
      for (const auto* memory : thread->ExtraMemory()) {
        if (memory->Address() == reinterpret_cast<uint64_t>(test_buffer)) {
          found_our_buffer = true;
          EXPECT_EQ(memory->Size(), 512u);

          ReadToString delegate;
          ASSERT_TRUE(memory->Read(&delegate));
          EXPECT_EQ(delegate.result.size(), 512u);
          EXPECT_EQ(delegate.result[128], 'B');
          EXPECT_EQ(delegate.result[129], 'A');
        }
      }
    }
  }
  EXPECT_TRUE(found_our_buffer);
}

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestCaptureMemoryPointedToByThreadStateHeapAndNonCanonical) {
  auto heap_buffer = std::make_unique<char[]>(1024);
  memset(heap_buffer.get(), 'A', 1024);
  heap_buffer[128] = 'B';

  // Allocate an explicitly untagged page (without `VM_FLAGS_MTE`) so the
  // address stays untagged even if stack MTE is ever enabled, and stays
  // in-bounds for `MaybeCaptureMemoryAround()`'s 512-byte capture window.
  vm_address_t untagged_region = 0;
  kern_return_t kr = vm_allocate(
      mach_task_self(), &untagged_region, vm_page_size, VM_FLAGS_ANYWHERE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM untagged_owner(untagged_region, vm_page_size);
  memset(reinterpret_cast<void*>(untagged_region), 'C', 1024);

  // Non-canonical bit outside `kMTETagMask` (bit 60) must fail cleanly and not
  // appear in captured memory.
  uint64_t non_canonical_ptr =
      ((untagged_region + 128) & ~internal::kMTETagMask) | (0x10ULL << 56);
  // Untagged memory carrying a synthetic non-zero bit 56 tag must not trigger
  // `EXC_ARM_MTE_CANONICAL_FAIL`.
  uint64_t tagged_untagged_ptr =
      ((untagged_region + 128) & ~internal::kMTETagMask) | (0x01ULL << 56);

  std::atomic<uint8_t> wait_for_main_thread(1);
  std::atomic<uint8_t> thread_started(0);
  static_assert(sizeof(std::atomic<uint8_t>) == 1);

  std::string thread_name("CaptureHeapMemThread");
  std::thread t([&]() {
    const ScopedSetThreadName scoped_set_thread_name(thread_name);
    void* ptr = heap_buffer.get() + 128;
    // Publish readiness and spin inside a single assembly block so no C++ calls
    // (e.g. `std::atomic::load()` at `-O0` or under sanitizers) can clobber the
    // pinned registers while the main thread captures thread state.
#if defined(ARCH_CPU_ARM64)
    register void* reg_ptr asm("x20") = ptr;
    register uint64_t reg_non_canonical asm("x21") = non_canonical_ptr;
    register uint64_t reg_tagged_untagged asm("x22") = tagged_untagged_ptr;
    asm volatile(
        "mov w9, #1\n"
        "stlrb w9, [%[started]]\n"
        "1:\n"
        "ldarb w9, [%[wait]]\n"
        "cbz w9, 2f\n"
        "yield\n"
        "b 1b\n"
        "2:\n"
        :
        : [started] "r"(&thread_started),
          [wait] "r"(&wait_for_main_thread),
          "r"(reg_ptr),
          "r"(reg_non_canonical),
          "r"(reg_tagged_untagged)
        : "x9", "memory");
#elif defined(ARCH_CPU_X86_64)
    register void* reg_ptr asm("r12") = ptr;
    register uint64_t reg_non_canonical asm("r13") = non_canonical_ptr;
    register uint64_t reg_tagged_untagged asm("r14") = tagged_untagged_ptr;
    asm volatile(
        "movb $1, (%[started])\n"
        "1:\n"
        "cmpb $0, (%[wait])\n"
        "je 2f\n"
        "pause\n"
        "jmp 1b\n"
        "2:\n"
        :
        : [started] "r"(&thread_started),
          [wait] "r"(&wait_for_main_thread),
          "r"(reg_ptr),
          "r"(reg_non_canonical),
          "r"(reg_tagged_untagged)
        : "cc", "memory");
#endif
  });

  while (thread_started.load(std::memory_order_acquire) == 0) {
    std::this_thread::yield();
  }

  WriteReportAndCloseWriter();

  wait_for_main_thread.store(0, std::memory_order_release);
  t.join();

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));

  const bool mte_enabled = internal::IsMemoryTaggingEnabled();
  const uint64_t expected_heap_addr =
      mte_enabled ? (reinterpret_cast<uint64_t>(heap_buffer.get()) &
                     ~internal::kMTETagMask)
                  : reinterpret_cast<uint64_t>(heap_buffer.get());
  const uint64_t expected_untagged_addr =
      static_cast<uint64_t>(untagged_region) & ~internal::kMTETagMask;

  bool found_heap_buffer = false;
  bool found_non_canonical = false;
  bool found_tagged_untagged = false;
  bool found_tagged_address_entry = false;
  for (const auto* thread : process_snapshot.Threads()) {
    if (thread->ThreadName() == thread_name) {
      for (const auto* memory : thread->ExtraMemory()) {
        if (memory->Address() == expected_heap_addr) {
          found_heap_buffer = true;
          EXPECT_EQ(memory->Size(), 512u);

          ReadToString delegate;
          ASSERT_TRUE(memory->Read(&delegate));
          EXPECT_EQ(delegate.result.size(), 512u);
          EXPECT_EQ(delegate.result[128], 'B');
          EXPECT_EQ(delegate.result[129], 'A');
        } else if (memory->Address() == non_canonical_ptr - 128) {
          found_non_canonical = true;
        } else if (memory->Address() == expected_untagged_addr) {
          found_tagged_untagged = true;
          EXPECT_EQ(memory->Size(), 512u);

          ReadToString delegate;
          ASSERT_TRUE(memory->Read(&delegate));
          EXPECT_EQ(delegate.result.size(), 512u);
          EXPECT_EQ(delegate.result[0], 'C');
          EXPECT_EQ(delegate.result[511], 'C');
        } else if (memory->Address() == tagged_untagged_ptr - 128) {
          found_tagged_address_entry = true;
        }
      }
    }
  }
  EXPECT_TRUE(found_heap_buffer);
  EXPECT_FALSE(found_non_canonical);
  EXPECT_FALSE(found_tagged_address_entry);
  if (mte_enabled) {
    EXPECT_TRUE(found_tagged_untagged);
  } else {
    EXPECT_FALSE(found_tagged_untagged);
  }
}

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestForcedVMRemapFullDumpAndModules) {
  internal::ScopedForceMemoryTaggingForTesting force_mte;

  WriteReportAndCloseWriter();

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
  EXPECT_GT(process_snapshot.Modules().size(), 0u);
  EXPECT_GT(process_snapshot.Threads().size(), 0u);
}

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestCaptureMemoryPointedToByThreadStateTaggedMemory) {
#if !defined(ARCH_CPU_ARM64) || !defined(VM_FLAGS_MTE)
  GTEST_SKIP() << "Hardware MTE requires ARM64 and VM_FLAGS_MTE";
#else
  if (!internal::IsMemoryTaggingEnabled()) {
    GTEST_SKIP() << "Hardware MTE is not enabled in this process";
  }

  vm_address_t mte_region = 0;
  kern_return_t kr = vm_allocate(mach_task_self(),
                                 &mte_region,
                                 vm_page_size,
                                 VM_FLAGS_ANYWHERE | VM_FLAGS_MTE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM mte_owner(mte_region, vm_page_size);

  // Assign tag 3 to [0, 128) and tag 7 to [128, 512) so the 512-byte register
  // capture window crosses an MTE granule tag boundary.
  for (size_t offset = 0; offset < 128; offset += 16) {
    vm_address_t granule = (mte_region + offset) | (0x3ULL << 56);
    SetMemoryTagForTesting(granule);
    memset(reinterpret_cast<void*>(granule), 'M', 16);
  }
  for (size_t offset = 128; offset < 512; offset += 16) {
    vm_address_t granule = (mte_region + offset) | (0x7ULL << 56);
    SetMemoryTagForTesting(granule);
    memset(reinterpret_cast<void*>(granule), 'T', 16);
  }
  uint64_t live_mte_ptr = (mte_region + 128) | (0x7ULL << 56);
  uint64_t stale_mte_ptr = (mte_region + 128) | (0x3ULL << 56);

  std::atomic<uint8_t> wait_for_main_thread(1);
  std::atomic<uint8_t> thread_started(0);
  static_assert(sizeof(std::atomic<uint8_t>) == 1);

  std::string thread_name("CaptureTaggedMemThread");
  std::thread t([&]() {
    const ScopedSetThreadName scoped_set_thread_name(thread_name);
    register uint64_t reg_live asm("x20") = live_mte_ptr;
    register uint64_t reg_stale asm("x21") = stale_mte_ptr;
    asm volatile(
        "mov w9, #1\n"
        "stlrb w9, [%[started]]\n"
        "1:\n"
        "ldarb w9, [%[wait]]\n"
        "cbz w9, 2f\n"
        "yield\n"
        "b 1b\n"
        "2:\n"
        :
        : [started] "r"(&thread_started),
          [wait] "r"(&wait_for_main_thread),
          "r"(reg_live),
          "r"(reg_stale)
        : "x9", "memory");
  });

  while (thread_started.load(std::memory_order_acquire) == 0) {
    std::this_thread::yield();
  }

  WriteReportAndCloseWriter();

  wait_for_main_thread.store(0, std::memory_order_release);
  t.join();

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));

  const uint64_t expected_untagged_mte =
      static_cast<uint64_t>(mte_region) & ~internal::kMTETagMask;
  bool found_mixed_mte = false;
  bool found_tagged_mte_entry = false;
  for (const auto* thread : process_snapshot.Threads()) {
    if (thread->ThreadName() == thread_name) {
      for (const auto* memory : thread->ExtraMemory()) {
        if (memory->Address() == expected_untagged_mte) {
          found_mixed_mte = true;
          EXPECT_EQ(memory->Size(), 512u);

          ReadToString delegate;
          ASSERT_TRUE(memory->Read(&delegate));
          EXPECT_EQ(delegate.result.size(), 512u);
          EXPECT_EQ(delegate.result[0], 'M');
          EXPECT_EQ(delegate.result[127], 'M');
          EXPECT_EQ(delegate.result[128], 'T');
          EXPECT_EQ(delegate.result[511], 'T');
        } else if ((memory->Address() & internal::kMTETagMask) != 0) {
          found_tagged_mte_entry = true;
        }
      }
    }
  }
  EXPECT_TRUE(found_mixed_mte);
  EXPECT_FALSE(found_tagged_mte_entry);
#endif
}

namespace {

class ScopedAnnotationsList {
 public:
  explicit ScopedAnnotationsList(AnnotationList* list)
      : previous_(CrashpadInfo::GetCrashpadInfo()->annotations_list()) {
    CrashpadInfo::GetCrashpadInfo()->set_annotations_list(list);
  }
  ~ScopedAnnotationsList() {
    CrashpadInfo::GetCrashpadInfo()->set_annotations_list(previous_);
  }

 private:
  AnnotationList* previous_;
};

class ScopedStopAndJoin {
 public:
  ScopedStopAndJoin(std::atomic<bool>* stop, std::thread* thread)
      : stop_(stop), thread_(thread) {}
  ~ScopedStopAndJoin() {
    stop_->store(true, std::memory_order_release);
    if (thread_->joinable()) {
      thread_->join();
    }
  }

 private:
  std::atomic<bool>* stop_;
  std::thread* thread_;
};

#if defined(ARCH_CPU_ARM64) && defined(VM_FLAGS_MTE)
template <RingBufferCapacity Capacity>
bool DecodeSingleRingBufferEntry(const AnnotationSnapshot& annotation,
                                 std::string* out) {
  RingBufferData<Capacity> data;
  if (!data.DeserializeFromBuffer(annotation.value.data(),
                                  annotation.value.size())) {
    return false;
  }
  LengthDelimitedRingBufferReader reader(data);
  std::vector<uint8_t> entry;
  if (!reader.Pop(entry)) {
    return false;
  }
  *out = std::string(reinterpret_cast<const char*>(entry.data()), entry.size());
  return !reader.Pop(entry);
}
#endif

}  // namespace

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestGuardedAnnotationLocksLiveSpinGuard) {
#if TARGET_OS_SIMULATOR
  if (HasMacOSBrokeDYLDTaskInfo()) {
    ASSERT_TRUE(LoggingRemoveFile(path()));
    return;
  }
#endif

  constexpr Annotation::Type kRingBufferType = Annotation::UserDefinedType(71);
  // Fill an 8 KiB ring buffer so `WritePropertyBytes()` holds the spin guard
  // across an actual file write, giving the background poller a wide window.
  // Declare annotations before `scoped_list` so `CrashpadInfo` is restored
  // before annotation storage is destroyed.
  RingBufferAnnotation<8192> ring_buffer(kRingBufferType, "#TEST# live_guard");
  RingBufferAnnotation<64> busy_ring_buffer(kRingBufferType,
                                            "#TEST# busy_guard");

  AnnotationList local_list;
  ScopedAnnotationsList scoped_list(&local_list);

  std::string payload(2048, 'X');
  ASSERT_TRUE(ring_buffer.Push(payload.data(), payload.size()));
  ASSERT_TRUE(ring_buffer.Push(payload.data(), payload.size()));
  ASSERT_TRUE(ring_buffer.Push(payload.data(), payload.size()));

  std::atomic<bool> stop(false);
  std::atomic<bool> poller_started(false);
  std::atomic<size_t> observed_locked(0);

  std::thread poller([&]() {
    poller_started.store(true, std::memory_order_release);
    size_t spins = 0;
    while (!stop.load(std::memory_order_acquire)) {
      {
        auto guard = ring_buffer.TryCreateScopedSpinGuard(/*timeout_ns=*/0);
        if (!guard) {
          observed_locked.fetch_add(1, std::memory_order_relaxed);
        }
        // Immediately release `guard` (if acquired) so the handler isn't
        // starved.
      }
      if ((++spins & 63) == 0) {
        std::this_thread::yield();
      }
    }
  });
  ScopedStopAndJoin join_poller(&stop, &poller);

  while (!poller_started.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }

  ScopedTempDir loop_dir;
  for (int i = 0;
       i < 500 && observed_locked.load(std::memory_order_relaxed) == 0;
       ++i) {
    base::FilePath iter_path =
        loop_dir.path().Append("iter_" + std::to_string(i));
    internal::IOSIntermediateDumpWriter iter_writer;
    ASSERT_TRUE(iter_writer.Open(iter_path));
    {
      internal::IOSIntermediateDumpWriter::ScopedRootMap root_map(&iter_writer);
      InProcessIntermediateDumpHandler::WriteModuleInfo(&iter_writer);
    }
    EXPECT_TRUE(iter_writer.Close());
    EXPECT_TRUE(LoggingRemoveFile(iter_path));
  }

  stop.store(true, std::memory_order_release);
  poller.join();

  // Proves `WriteCrashpadAnnotationsList()` acquired the spin guard on the live
  // `Annotation` rather than on the `ScopedVMRead` copy.
  EXPECT_GT(observed_locked.load(std::memory_order_relaxed), 0u);

  // Also verify normal capture (unlocked) and skip (pre-locked) behavior.
  ASSERT_TRUE(busy_ring_buffer.Push("busy", 4));
  auto busy_guard = busy_ring_buffer.TryCreateScopedSpinGuard(/*timeout_ns=*/0);
  ASSERT_TRUE(busy_guard.has_value());

  auto verify_dump = [&](const base::FilePath& dump_path) {
    internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
    ASSERT_TRUE(process_snapshot.InitializeWithFilePath(dump_path, {}));

    bool saw_live = false;
    bool saw_busy = false;
    for (const auto* module : process_snapshot.Modules()) {
      for (const auto& annotation : module->AnnotationObjects()) {
        if (annotation.name == "#TEST# live_guard") {
          saw_live = true;
          RingBufferData<8192> data;
          ASSERT_TRUE(data.DeserializeFromBuffer(annotation.value.data(),
                                                 annotation.value.size()));
          LengthDelimitedRingBufferReader reader(data);
          std::vector<uint8_t> entry;
          ASSERT_TRUE(reader.Pop(entry));
          EXPECT_EQ(entry.size(), payload.size());
        } else if (annotation.name == "#TEST# busy_guard") {
          saw_busy = true;
        }
      }
    }
    EXPECT_TRUE(saw_live);
    EXPECT_FALSE(saw_busy);
  };

  WriteReportAndCloseWriter();
  verify_dump(path());

  // Also exercise the guarded-annotation MTE path end to end on Simulator CQ.
  {
    internal::ScopedForceMemoryTaggingForTesting force_mte;
    base::FilePath mte_path = loop_dir.path().Append("forced_mte");
    internal::IOSIntermediateDumpWriter mte_writer;
    ASSERT_TRUE(mte_writer.Open(mte_path));
    {
      internal::IOSIntermediateDumpWriter::ScopedRootMap root_map(&mte_writer);
      InProcessIntermediateDumpHandler::WriteHeader(&mte_writer);
      InProcessIntermediateDumpHandler::WriteProcessInfo(&mte_writer, {});
      InProcessIntermediateDumpHandler::WriteSystemInfo(
          &mte_writer, system_data(), ClockMonotonicNanoseconds());
      InProcessIntermediateDumpHandler::WriteThreadInfo(&mte_writer, 0, 0);
      InProcessIntermediateDumpHandler::WriteModuleInfo(&mte_writer);
    }
    ASSERT_TRUE(mte_writer.Close());
    verify_dump(mte_path);
  }
}

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestGuardedAnnotationConcurrentWritesNoCorruption) {
#if TARGET_OS_SIMULATOR
  if (HasMacOSBrokeDYLDTaskInfo()) {
    ASSERT_TRUE(LoggingRemoveFile(path()));
    return;
  }
#endif

  constexpr Annotation::Type kRingBufferType = Annotation::UserDefinedType(72);
  RingBufferAnnotation<256> ring_buffer(kRingBufferType, "#TEST# racing_rb");

  AnnotationList local_list;
  ScopedAnnotationsList scoped_list(&local_list);
  ASSERT_TRUE(ring_buffer.Push("entry_00000000", 14));

  std::atomic<bool> stop(false);
  std::thread writer_thread([&]() {
    uint32_t seq = 1;
    char buf[15];
    while (!stop.load(std::memory_order_acquire)) {
      snprintf(buf, sizeof(buf), "entry_%08u", seq++);
      ring_buffer.Push(buf, 14);
      if ((seq & 15) == 0) {
        std::this_thread::yield();
      }
    }
  });
  ScopedStopAndJoin join_writer(&stop, &writer_thread);

  ScopedTempDir loop_dir;
  size_t captured_count = 0;
  for (int i = 0; i < 25 || (captured_count == 0 && i < 200); ++i) {
    base::FilePath iter_path =
        loop_dir.path().Append("race_" + std::to_string(i));
    internal::IOSIntermediateDumpWriter iter_writer;
    ASSERT_TRUE(iter_writer.Open(iter_path));
    {
      internal::IOSIntermediateDumpWriter::ScopedRootMap root_map(&iter_writer);
      InProcessIntermediateDumpHandler::WriteHeader(&iter_writer);
      InProcessIntermediateDumpHandler::WriteProcessInfo(&iter_writer, {});
      InProcessIntermediateDumpHandler::WriteSystemInfo(
          &iter_writer, system_data(), ClockMonotonicNanoseconds());
      InProcessIntermediateDumpHandler::WriteThreadInfo(&iter_writer, 0, 0);
      InProcessIntermediateDumpHandler::WriteModuleInfo(&iter_writer);
    }
    ASSERT_TRUE(iter_writer.Close());

    internal::ProcessSnapshotIOSIntermediateDump snapshot;
    ASSERT_TRUE(snapshot.InitializeWithFilePath(iter_path, {}));
    for (const auto* module : snapshot.Modules()) {
      for (const auto& annotation : module->AnnotationObjects()) {
        if (annotation.name != "#TEST# racing_rb") {
          continue;
        }
        ++captured_count;
        RingBufferData<256> data;
        ASSERT_TRUE(data.DeserializeFromBuffer(annotation.value.data(),
                                               annotation.value.size()));
        LengthDelimitedRingBufferReader reader(data);
        std::vector<uint8_t> entry;
        size_t popped = 0;
        while (reader.Pop(entry)) {
          ++popped;
          std::string s(reinterpret_cast<const char*>(entry.data()),
                        entry.size());
          ASSERT_EQ(s.size(), 14u);
          EXPECT_EQ(s.substr(0, 6), "entry_");
          entry.clear();
        }
        EXPECT_GT(popped, 0u);
      }
    }
  }

  stop.store(true, std::memory_order_release);
  writer_thread.join();
  EXPECT_GT(captured_count, 0u);

  // Clean up fixture dump file for TearDown().
  ASSERT_TRUE(LoggingRemoveFile(path()));
}

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestGuardedAnnotationTaggedMemory) {
#if !defined(ARCH_CPU_ARM64) || !defined(VM_FLAGS_MTE)
  GTEST_SKIP() << "Hardware MTE requires ARM64 and VM_FLAGS_MTE";
#else
  if (!internal::IsHardwareMemoryTaggingEnabled()) {
    GTEST_SKIP() << "Hardware MTE is not enabled in this process";
  }

  constexpr Annotation::Type kRingBufferType = Annotation::UserDefinedType(73);

  // Allocate backing memory before `scoped_list` so `CrashpadInfo` is restored
  // before the heap and `VM_FLAGS_MTE` regions are freed.
  auto heap_rb = std::make_unique<RingBufferAnnotation<64> >(
      kRingBufferType, "#TEST# mte_heap_rb");

  vm_address_t mte_region = 0;
  vm_size_t page_size = vm_page_size;
  kern_return_t kr = vm_allocate(mach_task_self(),
                                 &mte_region,
                                 page_size,
                                 VM_FLAGS_ANYWHERE | VM_FLAGS_MTE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM vm_owner(mte_region, page_size);

  AnnotationList local_list;
  ScopedAnnotationsList scoped_list(&local_list);

  // 1. Static (`__DATA`, untagged) guarded annotation. Placement-new into
  // static storage so repeated runs (`--gtest_repeat`) start with a fresh
  // `link_node_` and register cleanly on `local_list`.
  alignas(RingBufferAnnotation<64>) static unsigned char
      static_rb_storage[sizeof(RingBufferAnnotation<64>)];
  auto* static_rb = new (static_rb_storage)
      RingBufferAnnotation<64>(kRingBufferType, "#TEST# mte_static_rb");
  ASSERT_TRUE(static_rb->Push("static_val", 10));

  // 2. Heap (`malloc`, MTE-tagged under checked-allocations when backed by
  // system xzone allocator) guarded annotation.
  ASSERT_TRUE(heap_rb->Push("heap_val", 8));

  // 3, 4, 5. Explicit `VM_FLAGS_MTE` page holding a 16-byte-aligned valid
  // tagged annotation, an 8-byte-offset (unaligned across granule boundaries)
  // valid tagged annotation, and one whose granules are re-tagged to simulate a
  // stale pointer.
  const size_t tagged_size =
      (sizeof(RingBufferAnnotation<64>) + 31) & ~size_t{15};
  ASSERT_LE(tagged_size, 512u);
  ASSERT_LE(1024 + tagged_size, page_size);

  auto tag_range = [](vm_address_t base, size_t len, uint64_t tag) {
    for (size_t off = 0; off < len; off += 16) {
      SetMemoryTagForTesting((base + off) | (tag << 56));
    }
  };

  tag_range(mte_region, tagged_size, 0x5);
  auto* valid_mte_rb =
      new (reinterpret_cast<void*>(mte_region | (0x5ULL << 56)))
          RingBufferAnnotation<64>(kRingBufferType, "#TEST# mte_valid_rb");
  ASSERT_TRUE(valid_mte_rb->Push("mte_ok", 6));

  tag_range(mte_region + 512, tagged_size, 0x6);
  auto* unaligned_mte_rb =
      new (reinterpret_cast<void*>((mte_region + 512 + 8) | (0x6ULL << 56)))
          RingBufferAnnotation<64>(kRingBufferType, "#TEST# mte_unaligned_rb");
  ASSERT_TRUE(unaligned_mte_rb->Push("unalign_ok", 10));

  tag_range(mte_region + 1024, tagged_size, 0x5);
  auto* stale_mte_rb =
      new (reinterpret_cast<void*>((mte_region + 1024) | (0x5ULL << 56)))
          RingBufferAnnotation<64>(kRingBufferType, "#TEST# mte_stale_rb");
  ASSERT_TRUE(stale_mte_rb->Push("mte_stale", 9));
  // Re-tag the physical granules to 0x9 while `local_list` still holds the
  // tag-0x5 pointer; `ScopedVMMap` must reject it cleanly without faulting.
  tag_range(mte_region + 1024, tagged_size, 0x9);

  WriteReportAndCloseWriter();
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));

  std::string static_val;
  std::string heap_val;
  std::string mte_valid_val;
  std::string mte_unaligned_val;
  bool saw_stale = false;
  for (const auto* module : process_snapshot.Modules()) {
    for (const auto& annotation : module->AnnotationObjects()) {
      if (annotation.name == "#TEST# mte_static_rb") {
        ASSERT_TRUE(DecodeSingleRingBufferEntry<64>(annotation, &static_val));
      } else if (annotation.name == "#TEST# mte_heap_rb") {
        ASSERT_TRUE(DecodeSingleRingBufferEntry<64>(annotation, &heap_val));
      } else if (annotation.name == "#TEST# mte_valid_rb") {
        ASSERT_TRUE(
            DecodeSingleRingBufferEntry<64>(annotation, &mte_valid_val));
      } else if (annotation.name == "#TEST# mte_unaligned_rb") {
        ASSERT_TRUE(
            DecodeSingleRingBufferEntry<64>(annotation, &mte_unaligned_val));
      } else if (annotation.name == "#TEST# mte_stale_rb") {
        saw_stale = true;
      }
    }
  }
  EXPECT_EQ(static_val, "static_val");
  EXPECT_EQ(heap_val, "heap_val");
  EXPECT_EQ(mte_valid_val, "mte_ok");
  EXPECT_EQ(mte_unaligned_val, "unalign_ok");
  EXPECT_FALSE(saw_stale);
#endif
}

namespace {

struct TestCrashReporterAnnotations {
  uint64_t version;
  uint64_t message;
  uint64_t signature_string;
  uint64_t backtrace;
  uint64_t message2;
  uint64_t thread;
  uint64_t dialog_mode;
  uint64_t abort_cause;
};

// `crashpad_tests` does not otherwise emit `__DATA,__crash_info`, so placing a
// single test record in this section puts it at offset 0 where
// `WriteDataSegmentAnnotations()` reads `sizeof(crashreporter_annotations_t)`.
__attribute__((used, section("__DATA,__crash_info")))
TestCrashReporterAnnotations g_test_crash_info = {
    5,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
};

class ScopedTestCrashInfo {
 public:
  ScopedTestCrashInfo(uint64_t msg1, uint64_t msg2) {
    g_test_crash_info.message = msg1;
    g_test_crash_info.message2 = msg2;
  }

  ScopedTestCrashInfo(const ScopedTestCrashInfo&) = delete;
  ScopedTestCrashInfo& operator=(const ScopedTestCrashInfo&) = delete;

  ~ScopedTestCrashInfo() {
    g_test_crash_info.message = 0;
    g_test_crash_info.message2 = 0;
  }
};

}  // namespace

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestAppleCrashReporterAnnotations) {
#if TARGET_OS_SIMULATOR
  if (HasMacOSBrokeDYLDTaskInfo()) {
    ASSERT_TRUE(LoggingRemoveFile(path()));
    return;
  }
#endif

  static constexpr char kMsg1[] = "#TEST# crash_info_message_1";
  const std::string long_msg2 = "#TEST# " + std::string(4200, 'Y');

  {
    ScopedTestCrashInfo crash_info(
        reinterpret_cast<uint64_t>(kMsg1),
        reinterpret_cast<uint64_t>(long_msg2.c_str()));
    WriteReportAndCloseWriter();
  }

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));

  bool saw_msg1 = false;
  bool saw_msg2 = false;
  for (const auto* module : process_snapshot.Modules()) {
    for (const auto& annotation : module->AnnotationsVector()) {
      if (annotation == kMsg1) {
        saw_msg1 = true;
      } else if (annotation == long_msg2.substr(0, 4096)) {
        saw_msg2 = true;
      }
    }
  }
  EXPECT_TRUE(saw_msg1);
  EXPECT_TRUE(saw_msg2);
}

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestAppleCrashReporterAnnotationsInvalidPointer) {
#if TARGET_OS_SIMULATOR
  if (HasMacOSBrokeDYLDTaskInfo()) {
    ASSERT_TRUE(LoggingRemoveFile(path()));
    return;
  }
#endif

  static constexpr char kValidMsg2[] = "#TEST# valid_crash_info_msg2";
  // Non-canonical pointer with bits [63:60] set must not fault in the crash
  // handler and must not prevent `message2` from being captured.
  const uint64_t invalid_msg1 =
      reinterpret_cast<uint64_t>(kValidMsg2) | (0x10ULL << 56);

  {
    internal::ScopedForceMemoryTaggingForTesting force_mte;
    ScopedTestCrashInfo crash_info(invalid_msg1,
                                   reinterpret_cast<uint64_t>(kValidMsg2));
    WriteReportAndCloseWriter();
  }

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));

  int msg2_count = 0;
  for (const auto* module : process_snapshot.Modules()) {
    for (const auto& annotation : module->AnnotationsVector()) {
      if (annotation == kValidMsg2) {
        ++msg2_count;
      }
    }
  }
  EXPECT_EQ(msg2_count, 1);
}

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestAppleCrashReporterAnnotationsWithMTE) {
#if !defined(ARCH_CPU_ARM64) || !defined(VM_FLAGS_MTE)
  GTEST_SKIP() << "Hardware MTE requires ARM64 and VM_FLAGS_MTE";
#else
  if (!internal::IsHardwareMemoryTaggingEnabled()) {
    GTEST_SKIP() << "Hardware MTE is not enabled in this process";
  }

  vm_address_t mte_region = 0;
  const vm_size_t page_size = vm_page_size;
  kern_return_t kr = vm_allocate(mach_task_self(),
                                 &mte_region,
                                 page_size,
                                 VM_FLAGS_ANYWHERE | VM_FLAGS_MTE);
  ASSERT_EQ(kr, KERN_SUCCESS) << MachErrorMessage(kr, "vm_allocate");
  base::apple::ScopedMachVM vm_owner(mte_region, page_size);

  // Place a crash-info string spanning two differently-tagged granules and
  // point `message` at it with a third mismatched tag. Raw `strnlen()` would
  // raise `EXC_ARM_MTE_TAGCHECK_FAIL` here.
  vm_address_t g0 = mte_region | (0x3ULL << 56);
  vm_address_t g1 = (mte_region + 16) | (0x7ULL << 56);
  SetMemoryTagForTesting(g0);
  SetMemoryTagForTesting(g1);
  memcpy(reinterpret_cast<void*>(g0), "#TEST# mte_info_", 16);
  memcpy(reinterpret_cast<void*>(g1), "granule2\0", 9);

  {
    ScopedTestCrashInfo crash_info(mte_region | (0x9ULL << 56), 0);
    WriteReportAndCloseWriter();
  }

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));

  bool saw_mte_msg = false;
  for (const auto* module : process_snapshot.Modules()) {
    for (const auto& annotation : module->AnnotationsVector()) {
      if (annotation == "#TEST# mte_info_granule2") {
        saw_mte_msg = true;
      }
    }
  }
  EXPECT_TRUE(saw_mte_msg);
#endif
}

TEST_F(InProcessIntermediateDumpHandlerTest,
       TestExtraMemoryRangesStripsMTETag) {
#if TARGET_OS_SIMULATOR
  if (HasMacOSBrokeDYLDTaskInfo()) {
    ASSERT_TRUE(LoggingRemoveFile(path()));
    return;
  }
#endif

  // Isolate the test buffer in its own page so it cannot coalesce with stack.
  vm_address_t region = 0;
  const vm_size_t page_size = vm_page_size;
  ASSERT_EQ(
      vm_allocate(mach_task_self(), &region, page_size, VM_FLAGS_ANYWHERE),
      KERN_SUCCESS);
  base::apple::ScopedMachVM vm_owner(region, page_size);
  static constexpr char kPayload[] = "extra_mem_mte_strip";
  memcpy(reinterpret_cast<void*>(region), kPayload, sizeof(kPayload) - 1);

  SimpleAddressRangeBag extra_ranges;
  const uint64_t untagged_addr = static_cast<uint64_t>(region);
  const uint64_t tagged_addr = untagged_addr | (0x5ULL << 56);
  const uint64_t non_mte_top_byte_addr = untagged_addr | (0x10ULL << 56);
  const uint64_t tagged_null_addr = 0x05ULL << 56;
  extra_ranges.Insert(reinterpret_cast<void*>(tagged_addr),
                      sizeof(kPayload) - 1);
  extra_ranges.Insert(reinterpret_cast<void*>(non_mte_top_byte_addr),
                      sizeof(kPayload) - 1);
  extra_ranges.Insert(reinterpret_cast<void*>(tagged_null_addr), 16);

  {
    internal::ScopedForceMemoryTaggingForTesting force_mte;
    ScopedExtraRanges scoped_ranges(&extra_ranges);
    WriteReportAndCloseWriter();
  }

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
  ASSERT_EQ(process_snapshot.ExtraMemory().size(), 1u);
  const MemorySnapshot* memory = process_snapshot.ExtraMemory()[0];
  EXPECT_EQ(memory->Address(), untagged_addr);
  EXPECT_EQ(memory->Size(), sizeof(kPayload) - 1);
  ReadToString delegate;
  ASSERT_TRUE(memory->Read(&delegate));
  EXPECT_EQ(delegate.result, kPayload);
}

TEST_F(InProcessIntermediateDumpHandlerTest, TestExtraMemoryRangesWithMTE) {
#if !defined(ARCH_CPU_ARM64) || !defined(VM_FLAGS_MTE)
  GTEST_SKIP() << "Hardware MTE requires ARM64 and VM_FLAGS_MTE";
#else
  if (!internal::IsHardwareMemoryTaggingEnabled()) {
    GTEST_SKIP() << "Hardware MTE is not enabled in this process";
  }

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
  memcpy(reinterpret_cast<void*>(g1), "EXTRA_MEM_MTE_OK", 16);

  SimpleAddressRangeBag extra_ranges;
  extra_ranges.Insert(reinterpret_cast<void*>(g0), 32);

  {
    ScopedExtraRanges scoped_ranges(&extra_ranges);
    WriteReportAndCloseWriter();
  }

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
  ASSERT_EQ(process_snapshot.ExtraMemory().size(), 1u);
  const MemorySnapshot* memory = process_snapshot.ExtraMemory()[0];
  EXPECT_EQ(memory->Address(), static_cast<uint64_t>(mte_region));
  EXPECT_EQ(memory->Size(), 32u);
  ReadToString delegate;
  ASSERT_TRUE(memory->Read(&delegate));
  EXPECT_EQ(delegate.result, "0123456789abcdefEXTRA_MEM_MTE_OK");
#endif
}

TEST_F(InProcessIntermediateDumpHandlerTest, TestMalformedMachOLoadCommands) {
  auto append_bytes =
      [](std::vector<uint8_t>* buf, const void* data, size_t size) {
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(data);
        buf->insert(buf->end(), bytes, bytes + size);
      };

  constexpr uint8_t kNonZeroUuidBytes[16] = {
      1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  UUID expected_uuid;
  expected_uuid.InitializeFromBytes(kNonZeroUuidBytes);

  // 1. `cmdsize == 0` must break out without looping forever or reading the
  // trailing `LC_SOURCE_VERSION`.
  std::vector<uint8_t> cmdsize_zero_image;
  {
    mach_header_64 header = {};
    header.magic = MH_MAGIC_64;
    header.filetype = MH_DYLIB;
    header.ncmds = 2;
    header.sizeofcmds = sizeof(load_command) + sizeof(source_version_command);
    load_command bad_cmd = {};
    bad_cmd.cmd = LC_SOURCE_VERSION;
    bad_cmd.cmdsize = 0;
    source_version_command trailing_ver = {};
    trailing_ver.cmd = LC_SOURCE_VERSION;
    trailing_ver.cmdsize = sizeof(source_version_command);
    trailing_ver.version = 0x0001000200030004ULL;
    append_bytes(&cmdsize_zero_image, &header, sizeof(header));
    append_bytes(&cmdsize_zero_image, &bad_cmd, sizeof(bad_cmd));
    append_bytes(&cmdsize_zero_image, &trailing_ver, sizeof(trailing_ver));
  }

  // 2. Misaligned `cmdsize` (not a multiple of 8 on 64-bit Mach-O) must break
  // out without advancing to a misaligned load command.
  std::vector<uint8_t> cmdsize_misaligned_image;
  {
    constexpr uint32_t kMisalignedCmdSize = sizeof(load_command) + 4;
    mach_header_64 header = {};
    header.magic = MH_MAGIC_64;
    header.filetype = MH_DYLIB;
    header.ncmds = 2;
    header.sizeofcmds = kMisalignedCmdSize + sizeof(source_version_command);
    load_command bad_cmd = {};
    bad_cmd.cmd = LC_ID_DYLIB;
    bad_cmd.cmdsize = kMisalignedCmdSize;
    uint32_t pad = 0;
    source_version_command trailing_ver = {};
    trailing_ver.cmd = LC_SOURCE_VERSION;
    trailing_ver.cmdsize = sizeof(source_version_command);
    trailing_ver.version = 0x0001000200030004ULL;
    append_bytes(&cmdsize_misaligned_image, &header, sizeof(header));
    append_bytes(&cmdsize_misaligned_image, &bad_cmd, sizeof(bad_cmd));
    append_bytes(&cmdsize_misaligned_image, &pad, sizeof(pad));
    append_bytes(
        &cmdsize_misaligned_image, &trailing_ver, sizeof(trailing_ver));
  }

  // 3. `nsects` exceeding `cmdsize` must clamp to the sections that fit inside
  // `cmdsize` and still parse subsequent load commands.
  static constexpr char kBoundedMsg[] = "#TEST# bounded_nsects_msg";
  TestCrashReporterAnnotations bounded_crash_info = {};
  bounded_crash_info.version = 5;
  bounded_crash_info.message = reinterpret_cast<uint64_t>(kBoundedMsg);
  std::vector<uint8_t> nsects_overflow_image;
  {
    mach_header_64 header = {};
    header.magic = MH_MAGIC_64;
    header.filetype = MH_DYLIB;
    header.ncmds = 2;
    header.sizeofcmds =
        sizeof(segment_command_64) + sizeof(section_64) + sizeof(uuid_command);
    segment_command_64 seg = {};
    seg.cmd = LC_SEGMENT_64;
    seg.cmdsize = sizeof(segment_command_64) + sizeof(section_64);
    memcpy(seg.segname, SEG_DATA, sizeof(SEG_DATA));
    seg.nsects = 100;
    section_64 sect = {};
    memcpy(sect.sectname, "__crash_info", sizeof("__crash_info"));
    sect.addr = reinterpret_cast<uint64_t>(&bounded_crash_info);
    sect.size = sizeof(bounded_crash_info);
    uuid_command trailing_uuid = {};
    trailing_uuid.cmd = LC_UUID;
    trailing_uuid.cmdsize = sizeof(uuid_command);
    memcpy(trailing_uuid.uuid, kNonZeroUuidBytes, sizeof(kNonZeroUuidBytes));
    append_bytes(&nsects_overflow_image, &header, sizeof(header));
    append_bytes(&nsects_overflow_image, &seg, sizeof(seg));
    append_bytes(&nsects_overflow_image, &sect, sizeof(sect));
    append_bytes(&nsects_overflow_image, &trailing_uuid, sizeof(trailing_uuid));
  }

  // 4. 16-byte `segname` and `sectname` fields without a NUL terminator must
  // not read past 16 bytes or match shorter names.
  static constexpr char kUnmatchedSegMsg[] = "#TEST# unmatched_seg_msg";
  static constexpr char kUnmatchedSectMsg[] = "#TEST# unmatched_sect_msg";
  static constexpr char kMatchedMsg[] = "#TEST# matched_after_non_nul";
  TestCrashReporterAnnotations unmatched_seg_info = {};
  unmatched_seg_info.version = 5;
  unmatched_seg_info.message = reinterpret_cast<uint64_t>(kUnmatchedSegMsg);
  TestCrashReporterAnnotations unmatched_sect_info = {};
  unmatched_sect_info.version = 5;
  unmatched_sect_info.message = reinterpret_cast<uint64_t>(kUnmatchedSectMsg);
  TestCrashReporterAnnotations matched_info = {};
  matched_info.version = 5;
  matched_info.message = reinterpret_cast<uint64_t>(kMatchedMsg);
  std::vector<uint8_t> non_nul_names_image;
  {
    mach_header_64 header = {};
    header.magic = MH_MAGIC_64;
    header.filetype = MH_DYLIB;
    header.ncmds = 3;
    header.sizeofcmds = 3 * sizeof(segment_command_64) + 3 * sizeof(section_64);

    segment_command_64 text_seg = {};
    text_seg.cmd = LC_SEGMENT_64;
    text_seg.cmdsize = sizeof(segment_command_64);
    memcpy(text_seg.segname, "__TEXT0123456789", 16);
    text_seg.vmsize = 0x1234000;

    segment_command_64 dirty_seg = {};
    dirty_seg.cmd = LC_SEGMENT_64;
    dirty_seg.cmdsize = sizeof(segment_command_64) + sizeof(section_64);
    memcpy(dirty_seg.segname, "__DATA_DIRTYXXXX", 16);
    dirty_seg.nsects = 1;
    section_64 dirty_sect = {};
    memcpy(dirty_sect.sectname, "__crash_info", sizeof("__crash_info"));
    dirty_sect.addr = reinterpret_cast<uint64_t>(&unmatched_seg_info);
    dirty_sect.size = sizeof(unmatched_seg_info);

    segment_command_64 data_seg = {};
    data_seg.cmd = LC_SEGMENT_64;
    data_seg.cmdsize = sizeof(segment_command_64) + 2 * sizeof(section_64);
    memcpy(data_seg.segname, SEG_DATA, sizeof(SEG_DATA));
    data_seg.nsects = 2;
    section_64 bad_sect = {};
    memcpy(bad_sect.sectname, "__crash_infoXXXX", 16);
    bad_sect.addr = reinterpret_cast<uint64_t>(&unmatched_sect_info);
    bad_sect.size = sizeof(unmatched_sect_info);
    section_64 good_sect = {};
    memcpy(good_sect.sectname, "__crash_info", sizeof("__crash_info"));
    good_sect.addr = reinterpret_cast<uint64_t>(&matched_info);
    good_sect.size = sizeof(matched_info);

    append_bytes(&non_nul_names_image, &header, sizeof(header));
    append_bytes(&non_nul_names_image, &text_seg, sizeof(text_seg));
    append_bytes(&non_nul_names_image, &dirty_seg, sizeof(dirty_seg));
    append_bytes(&non_nul_names_image, &dirty_sect, sizeof(dirty_sect));
    append_bytes(&non_nul_names_image, &data_seg, sizeof(data_seg));
    append_bytes(&non_nul_names_image, &bad_sect, sizeof(bad_sect));
    append_bytes(&non_nul_names_image, &good_sect, sizeof(good_sect));
  }

  struct SyntheticImage {
    const char* name;
    const std::vector<uint8_t>* bytes;
  };
  const SyntheticImage images[] = {
      {"cmdsize_zero", &cmdsize_zero_image},
      {"cmdsize_misaligned", &cmdsize_misaligned_image},
      {"nsects_overflow", &nsects_overflow_image},
      {"non_nul_names", &non_nul_names_image},
  };

  {
    internal::IOSIntermediateDumpWriter::ScopedRootMap root_map(writer());
    InProcessIntermediateDumpHandler::WriteHeader(writer());
    InProcessIntermediateDumpHandler::WriteProcessInfo(writer(), {});
    InProcessIntermediateDumpHandler::WriteSystemInfo(
        writer(), system_data(), ClockMonotonicNanoseconds());
    InProcessIntermediateDumpHandler::WriteThreadInfo(writer(), 0, 0);
    internal::IOSIntermediateDumpWriter::ScopedArray modules_array(
        writer(), internal::IntermediateDumpKey::kModules);
    for (const auto& image : images) {
      internal::IOSIntermediateDumpWriter::ScopedArrayMap module_map(writer());
      writer()->AddPropertyCString(
          internal::IntermediateDumpKey::kName, 64, image.name);
      const uint64_t address = reinterpret_cast<uint64_t>(image.bytes->data());
      writer()->AddProperty(internal::IntermediateDumpKey::kAddress, &address);
      InProcessIntermediateDumpHandlerTestPeer::WriteModuleInfoAtAddress(
          writer(), address, /*is_dyld=*/false);
    }
  }
  EXPECT_TRUE(writer()->Close());

  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
  ASSERT_EQ(process_snapshot.Modules().size(), std::size(images));

  for (const auto* module : process_snapshot.Modules()) {
    if (module->Name() == "cmdsize_zero" ||
        module->Name() == "cmdsize_misaligned") {
      uint16_t v0 = 1;
      uint16_t v1 = 1;
      uint16_t v2 = 1;
      uint16_t v3 = 1;
      module->SourceVersion(&v0, &v1, &v2, &v3);
      EXPECT_EQ(v0, 0);
      EXPECT_EQ(v1, 0);
      EXPECT_EQ(v2, 0);
      EXPECT_EQ(v3, 0);
      EXPECT_TRUE(module->AnnotationsVector().empty());
    } else if (module->Name() == "nsects_overflow") {
      UUID uuid;
      uint32_t age = 0;
      module->UUIDAndAge(&uuid, &age);
      EXPECT_EQ(uuid, expected_uuid);
      ASSERT_EQ(module->AnnotationsVector().size(), 1u);
      EXPECT_EQ(module->AnnotationsVector()[0], kBoundedMsg);
    } else if (module->Name() == "non_nul_names") {
      EXPECT_EQ(module->Size(), 0u);
      ASSERT_EQ(module->AnnotationsVector().size(), 1u);
      EXPECT_EQ(module->AnnotationsVector()[0], kMatchedMsg);
    } else {
      ADD_FAILURE() << "Unexpected module: " << module->Name();
    }
  }
}

}  // namespace test
}  // namespace crashpad
