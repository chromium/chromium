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

#include <string.h>
#include <sys/utsname.h>

#include <atomic>
#include <iterator>
#include <memory>
#include <thread>

#include "base/apple/scoped_mach_vm.h"
#include "base/files/file_path.h"
#include "build/build_config.h"
#include "client/annotation.h"
#include "client/annotation_list.h"
#include "client/crashpad_info.h"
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

namespace crashpad {
namespace test {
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
  crashpad::SimpleAddressRangeBag* ios_extra_ranges =
      new crashpad::SimpleAddressRangeBag();
  crashpad::CrashpadInfo::GetCrashpadInfo()->set_extra_memory_ranges(
      ios_extra_ranges);
  ios_extra_ranges->Insert((void*)someExtraMemoryString->c_str(), 18);
  WriteReportAndCloseWriter();
  crashpad::CrashpadInfo::GetCrashpadInfo()->set_extra_memory_ranges(nullptr);
  internal::ProcessSnapshotIOSIntermediateDump process_snapshot;
  ASSERT_TRUE(process_snapshot.InitializeWithFilePath(path(), {}));
  ASSERT_EQ(process_snapshot.ExtraMemory().size(), 1LU);
  auto memory = process_snapshot.ExtraMemory()[0];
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
  bool found;
  for (auto minidump_memory : process_snapshot_minidump.ExtraMemory()) {
    if (minidump_memory->Address() ==
            reinterpret_cast<uint64_t>(someExtraMemoryString->c_str()) &&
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

}  // namespace test
}  // namespace crashpad
