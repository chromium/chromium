// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/allocator/partition_alloc_support.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/allocator/partition_alloc_features.h"
#include "base/base_switches.h"
#include "base/byte_size.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/debug/alias.h"
#include "base/debug/dump_without_crashing.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/sanitized_object.h"
#include "base/memory_coordinator/memory_pressure_source.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/gtest_util.h"
#include "base/test/mock_callback.h"
#include "base/test/multiprocess_test.h"
#include "base/test/scoped_amount_of_physical_memory_override.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread.h"
#include "build/build_config.h"
#include "partition_alloc/address_pool_manager.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/dangling_raw_ptr_checks.h"
#include "partition_alloc/in_slot_metadata.h"
#include "partition_alloc/page_allocator.h"
#include "partition_alloc/partition_alloc_base/cpu.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"

#if BUILDFLAG(IS_ANDROID) && !defined(ARCH_CPU_32_BITS)
#include "base/feature_list.h"
#include "base/metrics/field_trial.h"
#endif

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
#include "partition_alloc/partition_root.h"
#include "partition_alloc/scheduler_loop_quarantine_support.h"
#include "partition_alloc/shim/allocator_dispatch.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

#if BUILDFLAG(IS_IOS)
#include "base/ios/ios_util.h"
#endif

namespace base::allocator {

using testing::AllOf;
using testing::HasSubstr;

TEST(PartitionAllocSupportTest,
     ProposeSyntheticFinchTrials_DanglingPointerDetector) {
  std::string dpd_group =
      ProposeSyntheticFinchTrials()["DanglingPointerDetector"];

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  EXPECT_EQ(dpd_group, "Enabled");
#else
  EXPECT_EQ(dpd_group, "Disabled");
#endif
}

// - Death tests misbehave on Android, http://crbug.com/643760.
#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS) && !BUILDFLAG(IS_ANDROID) && \
    defined(GTEST_HAS_DEATH_TEST)

namespace {

// Install dangling raw_ptr handler and restore them when going out of scope.
class ScopedInstallDanglingRawPtrChecks {
 public:
  struct ConstructorParams {
    std::string mode = "crash";
    std::string type = "all";
  };
  explicit ScopedInstallDanglingRawPtrChecks(ConstructorParams params) {
    enabled_feature_list_.InitWithFeaturesAndParameters(
        {{features::kPartitionAllocDanglingPtr,
          {{"mode", params.mode}, {"type", params.type}}}},
        {/* disabled_features */});

    old_detected_fn_ = partition_alloc::GetDanglingRawPtrDetectedFn();
    old_dereferenced_fn_ = partition_alloc::GetDanglingRawPtrReleasedFn();
    InstallDanglingRawPtrChecks();
  }
  ScopedInstallDanglingRawPtrChecks()
      : ScopedInstallDanglingRawPtrChecks(ConstructorParams{}) {}
  ~ScopedInstallDanglingRawPtrChecks() {
    InstallDanglingRawPtrChecks();  // Check for leaks.
    partition_alloc::SetDanglingRawPtrDetectedFn(old_detected_fn_);
    partition_alloc::SetDanglingRawPtrReleasedFn(old_dereferenced_fn_);
  }

 private:
  test::ScopedFeatureList enabled_feature_list_;
  partition_alloc::DanglingRawPtrDetectedFn* old_detected_fn_;
  partition_alloc::DanglingRawPtrReleasedFn* old_dereferenced_fn_;
};

// Installs a release-exemption function returning `exempt`, and restores the
// previous one when going out of scope.
class ScopedReleaseExemption {
 public:
  explicit ScopedReleaseExemption(bool exempt)
      : old_fn_(GetDanglingRawPtrReleaseExemptFn()) {
    if (exempt) {
      SetDanglingRawPtrReleaseExemptFn([] { return true; });
    } else {
      SetDanglingRawPtrReleaseExemptFn([] { return false; });
    }
  }
  ~ScopedReleaseExemption() { SetDanglingRawPtrReleaseExemptFn(old_fn_); }

 private:
  DanglingRawPtrReleaseExemptFn* const old_fn_;
};

}  // namespace

TEST(PartitionAllocDanglingPtrChecks, Basic) {
  EXPECT_DEATH(
      {
        ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks;
        partition_alloc::GetDanglingRawPtrDetectedFn()(42);
        partition_alloc::GetDanglingRawPtrReleasedFn()(42);
      },
      AllOf(HasSubstr("[DanglingSignature]\t"),
            HasSubstr("[DanglingPtr](1/3) A raw_ptr/raw_ref is dangling."),
            HasSubstr("[DanglingPtr](2/3) First, the memory was freed at:"),
            HasSubstr("[DanglingPtr](3/3) Later, the dangling raw_ptr was "
                      "released at:")));
}

// The StackTrace buffer might run out of storage and not record where the
// memory was freed. Anyway, it must still report the error.
TEST(PartitionAllocDanglingPtrChecks, FreeNotRecorded) {
  EXPECT_DEATH(
      {
        ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks;
        partition_alloc::GetDanglingRawPtrReleasedFn()(42);
      },
      AllOf(HasSubstr("[DanglingSignature]\tmissing\tmissing\t"),
            HasSubstr("[DanglingPtr](1/3) A raw_ptr/raw_ref is dangling."),
            HasSubstr("[DanglingPtr](2/3) It was not recorded where the memory "
                      "was freed."),
            HasSubstr("[DanglingPtr](3/3) Later, the dangling raw_ptr was "
                      "released at:")));
}

// Some raw_ptr might never release their refcount. Make sure this causes a
// crash at test end / exit.
TEST(PartitionAllocDanglingPtrChecks, ReleaseNotRecorded) {
  EXPECT_DEATH(
      {
        ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks;
        partition_alloc::GetDanglingRawPtrDetectedFn()(42);
      },
      HasSubstr("A freed allocation is still referenced by a dangling pointer "
                "at exit, or at test end. Leaked raw_ptr/raw_ref "
                "could cause PartitionAlloc's quarantine memory bloat."
                "\n\n"
                "Memory was released on:"));
}

// Getting the same allocation reported twice in a row, without matching
// `DanglingRawPtrReleased` in between is unexpected. Make sure this kind of
// potential regression would be detected.
TEST(PartitionAllocDanglingPtrChecks, DoubleDetection) {
  EXPECT_DCHECK_DEATH_WITH(
      {
        ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks;
        partition_alloc::GetDanglingRawPtrDetectedFn()(42);
        partition_alloc::GetDanglingRawPtrDetectedFn()(42);
      },
      "Check failed: !entry \\|\\| entry->id != id");
}

// Free and release from two different tasks with cross task dangling pointer
// detection enabled.
TEST(PartitionAllocDanglingPtrChecks, CrossTask) {
  BASE_EXPECT_DEATH(
      {
        ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks({
            .type = "cross_task",
        });

        base::test::TaskEnvironment task_environment;
        task_environment.GetMainThreadTaskRunner()->PostTask(
            FROM_HERE,
            base::BindOnce(partition_alloc::GetDanglingRawPtrDetectedFn(), 42));
        task_environment.GetMainThreadTaskRunner()->PostTask(
            FROM_HERE,
            base::BindOnce(partition_alloc::GetDanglingRawPtrReleasedFn(), 42));

        task_environment.RunUntilIdle();
      },
      AllOf(HasSubstr("[DanglingSignature]\t"),
            HasSubstr("[DanglingPtr](1/3) A raw_ptr/raw_ref is dangling."),
            HasSubstr("[DanglingPtr](2/3) First, the memory was freed at:"),
            HasSubstr("[DanglingPtr](3/3) Later, the dangling raw_ptr was "
                      "released at:")));
}

TEST(PartitionAllocDanglingPtrChecks, CrossTaskIgnoredFailuresClearsCache) {
  ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks({
      .type = "cross_task",
  });

  base::test::TaskEnvironment task_environment;
  partition_alloc::GetDanglingRawPtrDetectedFn()(42);
  partition_alloc::GetDanglingRawPtrReleasedFn()(42);
  task_environment.GetMainThreadTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(partition_alloc::GetDanglingRawPtrReleasedFn(), 42));
  task_environment.RunUntilIdle();
}

TEST(PartitionAllocDanglingPtrChecks, CrossTaskIgnoresNoTask) {
  ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks({
      .type = "cross_task",
  });

  partition_alloc::GetDanglingRawPtrDetectedFn()(42);
  partition_alloc::GetDanglingRawPtrReleasedFn()(42);
}

TEST(PartitionAllocDanglingPtrChecks, CrossTaskIgnoresSameTask) {
  ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks({
      .type = "cross_task",
  });

  base::test::TaskEnvironment task_environment;
  task_environment.GetMainThreadTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce([] {
        partition_alloc::GetDanglingRawPtrDetectedFn()(37);
        partition_alloc::GetDanglingRawPtrReleasedFn()(37);
      }));
  task_environment.RunUntilIdle();
}

TEST(PartitionAllocDanglingPtrChecks, CrossTaskNoFreeConsideredCrossTask) {
  ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks({
      .type = "cross_task",
  });
  partition_alloc::GetDanglingRawPtrReleasedFn()(42);
}

TEST(PartitionAllocDanglingPtrChecks, ReleaseExempt) {
  ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks;
  ScopedReleaseExemption scoped_exemption(/*exempt=*/true);
  partition_alloc::GetDanglingRawPtrDetectedFn()(42);
  partition_alloc::GetDanglingRawPtrReleasedFn()(42);
}

TEST(PartitionAllocDanglingPtrChecks, ReleaseNotExemptReported) {
  EXPECT_DEATH(
      {
        ScopedInstallDanglingRawPtrChecks scoped_install_dangling_checks;
        ScopedReleaseExemption outer_exemption(/*exempt=*/false);
        {
          ScopedReleaseExemption inner_exemption(/*exempt=*/true);
          partition_alloc::GetDanglingRawPtrDetectedFn()(41);
          partition_alloc::GetDanglingRawPtrReleasedFn()(41);
        }
        partition_alloc::GetDanglingRawPtrDetectedFn()(42);
        partition_alloc::GetDanglingRawPtrReleasedFn()(42);
      },
      HasSubstr("[DanglingPtr](1/3) A raw_ptr/raw_ref is dangling."));
}

TEST(PartitionAllocDanglingPtrChecks,
     ExtractDanglingPtrSignatureMacStackTrace) {
  const std::string stack_trace_output =
      "0   lib_1  0x0000000115fdfa12 base::F1(**) + 18\r\n"
      "1   lib_1  0x0000000115ec0043 base::F2() + 19\r\n"
      "2   lib_1  0x000000011601fb01 "
      "allocator_shim::internal::PartitionFree(foo) + 13265\r\n"
      "3   lib_1  0x0000000114831027 base::F3(bar) + 42\r\n"
      "4   lib_2  0x00000001148eae35 base::F4() + 437\r\n";
  EXPECT_EQ("base::F3(bar)",
            PartitionAllocSupport::ExtractDanglingPtrSignatureForTests(
                stack_trace_output));
}

TEST(PartitionAllocDanglingPtrChecks, ExtractDanglingPtrSignatureMacTaskTrace) {
  const std::string task_trace_output =
      "Task trace:\r\n"
      "0   lib_1  0x00000001161fd431 base::F1() + 257\r\n"
      "1   lib_1  0x0000000115a49404 base::F2() + 68\r\n";
  EXPECT_EQ("base::F1()",
            PartitionAllocSupport::ExtractDanglingPtrSignatureForTests(
                task_trace_output));
}

TEST(PartitionAllocDanglingPtrChecks,
     ExtractDanglingPtrSignatureWindowsStackTrace) {
  const std::string stack_trace_output =
      "\tbase::F1 [0x055643C3+19] (o:\\base\\F1.cc:329)\r\n"
      "\tallocator_shim::internal::PartitionFree [0x0648F87B+5243] "
      "(o:\\path.cc:441)\r\n"
      "\t_free_base [0x0558475D+29] (o:\\file_path.cc:142)\r\n"
      "\tbase::F2 [0x04E5B317+23] (o:\\base\\F2.cc:91)\r\n"
      "\tbase::F3 [0x04897800+544] (o:\\base\\F3.cc:638)\r\n";
  EXPECT_EQ("base::F2",
            PartitionAllocSupport::ExtractDanglingPtrSignatureForTests(
                stack_trace_output));
}

TEST(PartitionAllocDanglingPtrChecks,
     ExtractDanglingPtrSignatureWindowsTaskTrace) {
  const std::string task_trace_output =
      "Task trace:\r\n"
      "\tbase::F1 [0x049068A3+813] (o:\\base\\F1.cc:207)\r\n"
      "\tbase::F2 [0x0490614C+192] (o:\\base\\F2.cc:116)\r\n";
  EXPECT_EQ("base::F1",
            PartitionAllocSupport::ExtractDanglingPtrSignatureForTests(
                task_trace_output));
}

#endif

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
TEST(PartitionAllocSupportTest,
     ProposeSyntheticFinchTrials_MemoryTaggingDogfood) {
  {
    test::ScopedFeatureList scope;
    scope.InitWithFeatures({}, {features::kPartitionAllocMemoryTagging});

    auto trials = ProposeSyntheticFinchTrials();

    auto group_iter = trials.find("MemoryTaggingDogfood");
    EXPECT_EQ(group_iter, trials.end());
  }

  {
    test::ScopedFeatureList scope;
    scope.InitWithFeatures({features::kPartitionAllocMemoryTagging}, {});

    auto trials = ProposeSyntheticFinchTrials();

    std::string expectation =
        partition_alloc::internal::base::CPU::GetInstanceNoAllocation()
                .has_mte()
            ? "Enabled"
            : "Disabled";
    auto group_iter = trials.find("MemoryTaggingDogfood");
    EXPECT_NE(group_iter, trials.end());
    EXPECT_EQ(group_iter->second, expectation);
  }
}
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

class MemoryReclaimerSupportTest : public ::testing::Test {
 public:
  void SetUp() override {
    MemoryReclaimerSupport::Instance().ResetForTesting();
  }

 protected:
  test::ScopedFeatureList feature_list_;
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(MemoryReclaimerSupportTest, StartSeveralTimes) {
  test::ScopedFeatureList feature_list{
      base::features::kPartitionAllocMemoryReclaimer};
  auto& instance = MemoryReclaimerSupport::Instance();
  EXPECT_FALSE(instance.has_pending_task_for_testing());
  instance.Start(task_environment_.GetMainThreadTaskRunner());
  instance.Start(task_environment_.GetMainThreadTaskRunner());
  instance.Start(task_environment_.GetMainThreadTaskRunner());
  // Only one task.
  EXPECT_TRUE(instance.has_pending_task_for_testing());
  EXPECT_EQ(1u, task_environment_.GetPendingMainThreadTaskCount());
}

TEST_F(MemoryReclaimerSupportTest, ForegroundToBackground) {
  test::ScopedFeatureList feature_list{
      base::features::kPartitionAllocMemoryReclaimer};
  auto& instance = MemoryReclaimerSupport::Instance();
  EXPECT_FALSE(instance.has_pending_task_for_testing());
  instance.Start(task_environment_.GetMainThreadTaskRunner());
  EXPECT_TRUE(instance.has_pending_task_for_testing());
  EXPECT_EQ(1u, task_environment_.GetPendingMainThreadTaskCount());

  task_environment_.FastForwardBy(
      MemoryReclaimerSupport::kFirstPAPurgeOrReclaimDelay);
  // Task gets reposted.
  EXPECT_TRUE(instance.has_pending_task_for_testing());
  EXPECT_EQ(1u, task_environment_.GetPendingMainThreadTaskCount());

  instance.SetForegrounded(false);
  task_environment_.FastForwardBy(MemoryReclaimerSupport::GetInterval());
  // But not once in background.
  EXPECT_FALSE(instance.has_pending_task_for_testing());
  EXPECT_EQ(0u, task_environment_.GetPendingMainThreadTaskCount());
}

TEST_F(MemoryReclaimerSupportTest, ForegroundToBackgroundAndBack) {
  test::ScopedFeatureList feature_list{
      base::features::kPartitionAllocMemoryReclaimer};
  auto& instance = MemoryReclaimerSupport::Instance();
  instance.Start(task_environment_.GetMainThreadTaskRunner());
  task_environment_.FastForwardBy(
      MemoryReclaimerSupport::kFirstPAPurgeOrReclaimDelay);

  // Task gets reposted.
  EXPECT_TRUE(instance.has_pending_task_for_testing());
  EXPECT_EQ(1u, task_environment_.GetPendingMainThreadTaskCount());

  instance.SetForegrounded(false);
  task_environment_.FastForwardBy(MemoryReclaimerSupport::GetInterval());
  // But not once in background.
  EXPECT_FALSE(instance.has_pending_task_for_testing());
  EXPECT_EQ(0u, task_environment_.GetPendingMainThreadTaskCount());

  // Until we go to foreground again.
  instance.SetForegrounded(true);
  EXPECT_TRUE(instance.has_pending_task_for_testing());
  EXPECT_EQ(1u, task_environment_.GetPendingMainThreadTaskCount());
}

TEST(PartitionAllocSupportTest, GetProcessTypeIdentifierBrowser) {
  test::ScopedCommandLine scoped_command_line;
  EXPECT_EQ("browser", GetProcessTypeIdentifier());
}

TEST(PartitionAllocSupportTest, GetProcessTypeIdentifierRenderer) {
  test::ScopedCommandLine scoped_command_line;
  CommandLine* cl = scoped_command_line.GetProcessCommandLine();
  cl->AppendSwitchASCII("type", "renderer");
  EXPECT_EQ("renderer", GetProcessTypeIdentifier());
}

TEST(PartitionAllocSupportTest, GetProcessTypeIdentifierUtility) {
  test::ScopedCommandLine scoped_command_line;
  CommandLine* cl = scoped_command_line.GetProcessCommandLine();
  cl->AppendSwitchASCII("type", "utility");
  EXPECT_EQ("utility", GetProcessTypeIdentifier());
}

TEST(PartitionAllocSupportTest, GetProcessTypeIdentifierUtilitySubType) {
  test::ScopedCommandLine scoped_command_line;
  CommandLine* cl = scoped_command_line.GetProcessCommandLine();
  cl->AppendSwitchASCII("type", "utility");
  cl->AppendSwitchASCII("utility-sub-type", "network.mojom.NetworkService");
  EXPECT_EQ("utility.network.mojom.NetworkService", GetProcessTypeIdentifier());
}

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && \
    PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) && \
    !PA_BUILDFLAG(FORCE_DISABLE_BACKUP_REF_PTR_FEATURE)
TEST(PartitionAllocSupportTest, GetBrpConfiguration) {
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPartitionAllocBackupRefPtr);
  PartitionAllocSupport::BrpConfiguration config =
      PartitionAllocSupport::GetBrpConfiguration("");
#if BUILDFLAG(IS_IOS)
  EXPECT_EQ(config.enable_brp, ios::IsRunningOnOrLater(26, 5, 0));
#else
  EXPECT_TRUE(config.enable_brp);
#endif
  EXPECT_FALSE(config.suppress_corruption_detected_crash);
}
#endif

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
class HighBrpRefCountDumpTest : public testing::Test {
 protected:
  void SetUp() override {
    current_instance_ = this;
    dump_count_ = 0;
    old_detected_fn_ =
        partition_alloc::GetHighBrpRefCountDetectedFnForTesting();
    partition_alloc::SetHighBrpRefCountDetectedFn(nullptr);
    debug::ResetDumpWithoutCrashingThrottlingForTesting();
    debug::SetDumpWithoutCrashingFunction(&OnDumpWithoutCrashing);
  }

  void TearDown() override {
    partition_alloc::SetHighBrpRefCountDetectedFn(old_detected_fn_);
    debug::SetDumpWithoutCrashingFunction(nullptr);
    debug::ResetDumpWithoutCrashingThrottlingForTesting();
    current_instance_ = nullptr;
  }

  int dump_count() const { return dump_count_; }

 private:
  static void OnDumpWithoutCrashing() {
    ASSERT_NE(current_instance_, nullptr);
    ++current_instance_->dump_count_;
    // Reset DumpWithoutCrashing location throttling so subsequent test cases
    // are not affected by 24h location throttling.
    debug::ResetDumpWithoutCrashingThrottlingForTesting();
  }

  inline static constinit HighBrpRefCountDumpTest* current_instance_ = nullptr;
  partition_alloc::HighBrpRefCountDetectedFn* old_detected_fn_ = nullptr;
  int dump_count_ = 0;
};

TEST_F(HighBrpRefCountDumpTest, InstallsDumpCallbackWhenEnabled) {
  ConfigureHighBrpRefCountDumpForTesting(/*enable_brp=*/true);

  partition_alloc::HighBrpRefCountDetectedFn* fn =
      partition_alloc::GetHighBrpRefCountDetectedFnForTesting();
  ASSERT_NE(fn, nullptr);
  fn();
  EXPECT_EQ(dump_count(), 1);
}

TEST_F(HighBrpRefCountDumpTest, DisabledWhenBrpDisabled) {
  ConfigureHighBrpRefCountDumpForTesting(/*enable_brp=*/true);
  ASSERT_NE(partition_alloc::GetHighBrpRefCountDetectedFnForTesting(), nullptr);

  ConfigureHighBrpRefCountDumpForTesting(/*enable_brp=*/false);
  EXPECT_EQ(partition_alloc::GetHighBrpRefCountDetectedFnForTesting(), nullptr);
}

TEST_F(HighBrpRefCountDumpTest, KillSwitchDisablesDump) {
  // Arm the hook first so this verifies disabling the kill switch disarms a
  // previously installed callback rather than merely leaving it unset.
  ConfigureHighBrpRefCountDumpForTesting(/*enable_brp=*/true);
  ASSERT_NE(partition_alloc::GetHighBrpRefCountDetectedFnForTesting(), nullptr);

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kPartitionAllocDumpOnHighBrpRefCount);
  ConfigureHighBrpRefCountDumpForTesting(/*enable_brp=*/true);
  EXPECT_EQ(partition_alloc::GetHighBrpRefCountDetectedFnForTesting(), nullptr);
}
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

#if PA_BUILDFLAG(HAS_64_BIT_POINTERS) && BUILDFLAG(IS_POSIX)
class PartitionAllocMemoryPressureTest : public testing::Test {
 protected:
  static constexpr size_t kTestPoolPages = 100;
  static constexpr size_t kTestPoolSize =
      kTestPoolPages * partition_alloc::internal::kSuperPageSize;
  static constexpr auto kPoolHandle =
      partition_alloc::internal::kConfigurablePoolHandle;

  void SetUp() override {
    base_address_ = partition_alloc::AllocPages(
        kTestPoolSize, partition_alloc::internal::kSuperPageSize,
        partition_alloc::PageAccessibilityConfiguration(
            partition_alloc::PageAccessibilityConfiguration::kInaccessible),
        partition_alloc::PageTag::kPartitionAlloc);
    ASSERT_NE(base_address_, 0u);
    manager().Add(kPoolHandle, base_address_, kTestPoolSize);
  }

  void TearDown() override {
    PartitionAllocMemoryPressureMonitor::Instance().ResetForTesting();
    manager().Remove(kPoolHandle);
    partition_alloc::FreePages(base_address_, kTestPoolSize);
  }

  partition_alloc::internal::AddressPoolManager& manager() {
    return partition_alloc::internal::AddressPoolManager::GetInstance();
  }

  test::TaskEnvironment task_environment_;
  uintptr_t base_address_ = 0;
};

TEST_F(PartitionAllocMemoryPressureTest, MonitorEndToEnd) {
  MemoryPressureSource source;
  MockCallback<MemoryPressureSource::Callback> on_level_updated;
  CallbackListSubscription subscription =
      source.AddCallback(on_level_updated.Get());

  auto& monitor = PartitionAllocMemoryPressureMonitor::Instance();
  monitor.Start(task_environment_.GetMainThreadTaskRunner());

  // 1. Transition to CRITICAL pressure (reserve 90 out of 100 pages = 90%).
  base::RunLoop critical_run_loop;
  EXPECT_CALL(on_level_updated, Run(base::MEMORY_PRESSURE_LEVEL_CRITICAL))
      .WillOnce([&] { critical_run_loop.Quit(); });

  uintptr_t addr1 = manager().Reserve(
      kPoolHandle, 0, 90 * partition_alloc::internal::kSuperPageSize);
  ASSERT_NE(addr1, 0u);
  critical_run_loop.Run();

  // Unreserve 2 pages to 88% (inside (85%, 90%) hysteresis deadband) -> should
  // not trigger MEMORY_PRESSURE_LEVEL_NONE.
  manager().UnreserveAndDecommit(
      kPoolHandle, addr1 + 88 * partition_alloc::internal::kSuperPageSize,
      2 * partition_alloc::internal::kSuperPageSize);
  EXPECT_EQ(PartitionAllocSupport::GetMemoryPressureLevel(),
            PartitionAllocSupport::MemoryPressureLevel::kCriticalPressure);

  // 2. Transition back to NONE pressure (unreserve 3 more pages -> 85% = 90% -
  // 5%).
  base::RunLoop none_run_loop;
  EXPECT_CALL(on_level_updated, Run(base::MEMORY_PRESSURE_LEVEL_NONE))
      .WillOnce([&] { none_run_loop.Quit(); });

  manager().UnreserveAndDecommit(
      kPoolHandle, addr1 + 85 * partition_alloc::internal::kSuperPageSize,
      3 * partition_alloc::internal::kSuperPageSize);
  none_run_loop.Run();

  manager().UnreserveAndDecommit(
      kPoolHandle, addr1, 85 * partition_alloc::internal::kSuperPageSize);
}

TEST_F(PartitionAllocMemoryPressureTest, MonitorStartupAlreadyCritical) {
  MemoryPressureSource source;
  MockCallback<MemoryPressureSource::Callback> on_level_updated;
  CallbackListSubscription subscription =
      source.AddCallback(on_level_updated.Get());

  // Allocate 92 out of 100 pages (92% >= 90%) BEFORE starting monitor.
  uintptr_t addr = manager().Reserve(
      kPoolHandle, 0, 92 * partition_alloc::internal::kSuperPageSize);
  ASSERT_NE(addr, 0u);
  EXPECT_EQ(PartitionAllocSupport::GetMemoryPressureLevel(),
            PartitionAllocSupport::MemoryPressureLevel::kCriticalPressure);

  // Starting the monitor when already critical should immediately trigger
  // MEMORY_PRESSURE_LEVEL_CRITICAL.
  base::RunLoop critical_run_loop;
  EXPECT_CALL(on_level_updated, Run(base::MEMORY_PRESSURE_LEVEL_CRITICAL))
      .WillOnce([&] { critical_run_loop.Quit(); });

  auto& monitor = PartitionAllocMemoryPressureMonitor::Instance();
  monitor.Start(task_environment_.GetMainThreadTaskRunner());
  critical_run_loop.Run();

  manager().UnreserveAndDecommit(
      kPoolHandle, addr, 92 * partition_alloc::internal::kSuperPageSize);
}
#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS) && BUILDFLAG(IS_POSIX)

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && !BUILDFLAG(IS_IOS) && \
    !defined(ADDRESS_SANITIZER)
namespace {

constexpr char kRendererLazyQuarantineConfigJson[] =
    R"({"*":{"amsc":{"enable-quarantine":true,)"
    R"("branch-capacity-in-bytes":524288}},"renderer":{"main":{)"
    R"("enable-quarantine":true,"activate-lazily":true}}})";

constexpr char kRendererLazyDefaultQuarantineConfigJson[] =
    R"({"renderer":{"*":{"enable-quarantine":true,"activate-lazily":true}}})";

struct TestSanitizedObject {
  SANITIZED_OBJECT();

 public:
  int value = 0x12345678;
};

// Allocates and frees via the standard malloc/free allocator shim so both the
// AdvancedChecks dispatch and the current thread's SchedulerLoopQuarantine
// branch are exercised.
bool IsCurrentThreadShimQuarantineActive() {
  partition_alloc::PartitionRoot* root =
      allocator_shim::internal::PartitionAllocMalloc::Allocator();
  CHECK(root);
  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          root);
  void* ptr = malloc(64);
  debug::Alias(&ptr);
  CHECK(ptr);
  CHECK(!branch_accessor.IsQuarantined(ptr));
  free(ptr);
  return branch_accessor.IsQuarantined(ptr);
}

void InitQuarantineTestFeatures(test::ScopedFeatureList& feature_list,
                                const char* enabled_processes,
                                const char* config_json) {
  feature_list.InitWithFeaturesAndParameters(
      {{features::kPartitionAllocWithAdvancedChecks,
        {{"enabled-processes", enabled_processes}}},
       {features::kPartitionAllocSchedulerLoopQuarantine,
        {{features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
          config_json}}}},
      {});
}

void RunQuarantineChildTest(const char* child_main_name) {
  Process child = SpawnMultiProcessTestChild(
      child_main_name, GetMultiProcessTestChildBaseCommandLine(),
      LaunchOptions());
  ASSERT_TRUE(child.IsValid());
  int exit_code = -1;
  ASSERT_TRUE(WaitForMultiprocessTestChildExit(
      child, TestTimeouts::action_max_timeout(), &exit_code));
  EXPECT_EQ(0, exit_code);
}

}  // namespace

MULTIPROCESS_TEST_MAIN(ActivateMiracleObjectBrowserMainThreadChild) {
  // Omitting `activate-lazily` on `browser/main` defaults to true so existing
  // Finch configs preserve deferred browser startup.
  static constexpr char kConfigJson[] =
      R"({"*":{"amsc":{"enable-quarantine":true,)"
      R"("branch-capacity-in-bytes":524288}},"browser":{"main":{)"
      R"("enable-quarantine":true}}})";
  test::ScopedFeatureList feature_list;
  InitQuarantineTestFeatures(feature_list, "browser-only", kConfigJson);
  test::TaskEnvironment task_environment;

  const allocator_shim::AllocatorDispatch* initial_dispatch =
      allocator_shim::GetCustomDispatchForTesting();
  PartitionAllocSupport* support = PartitionAllocSupport::Get();
  support->ReconfigureEarlyish("");
  support->ReconfigureAfterFeatureListInit("");
  support->ReconfigureAfterTaskRunnerInit("");

  // Before activation: AdvancedChecks and `kMain` quarantine must remain
  // disabled.
  CHECK_EQ(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(!IsCurrentThreadShimQuarantineActive());

  // Activating on the browser main thread synchronously installs AdvancedChecks
  // and activates `kMain`.
  ActivateMiracleObject();
  CHECK_NE(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(IsCurrentThreadShimQuarantineActive());
  return 0;
}

MULTIPROCESS_TEST_MAIN(ActivateMiracleObjectEagerBrowserChild) {
  static constexpr char kConfigJson[] =
      R"({"*":{"amsc":{"enable-quarantine":true,)"
      R"("branch-capacity-in-bytes":524288}},"browser":{"main":{)"
      R"("enable-quarantine":true,"activate-lazily":false}}})";
  test::ScopedFeatureList feature_list;
  InitQuarantineTestFeatures(feature_list, "browser-only", kConfigJson);
  test::TaskEnvironment task_environment;

  const allocator_shim::AllocatorDispatch* initial_dispatch =
      allocator_shim::GetCustomDispatchForTesting();
  PartitionAllocSupport* support = PartitionAllocSupport::Get();
  support->ReconfigureEarlyish("");
  support->ReconfigureAfterFeatureListInit("");

  // With `"activate-lazily": false`, both AdvancedChecks and `kMain` quarantine
  // are active eagerly in the browser process right after
  // `ReconfigureAfterFeatureListInit()`.
  CHECK_NE(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(IsCurrentThreadShimQuarantineActive());
  return 0;
}

MULTIPROCESS_TEST_MAIN(ActivateMiracleObjectMainThreadChild) {
  CommandLine::ForCurrentProcess()->AppendSwitchASCII("type", "renderer");
  test::ScopedFeatureList feature_list;
  InitQuarantineTestFeatures(feature_list, "browser-and-renderer",
                             kRendererLazyQuarantineConfigJson);
  test::TaskEnvironment task_environment;

  const allocator_shim::AllocatorDispatch* initial_dispatch =
      allocator_shim::GetCustomDispatchForTesting();
  PartitionAllocSupport* support = PartitionAllocSupport::Get();
  support->ReconfigureEarlyish("renderer");
  support->ReconfigureAfterFeatureListInit("renderer");
  support->ReconfigureAfterTaskRunnerInit("renderer");

  // Before activation: AdvancedChecks and `kMain` quarantine must remain
  // disabled.
  CHECK_EQ(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(!IsCurrentThreadShimQuarantineActive());

  // AMSC (`SANITIZED_OBJECT()`) bypasses the shim dispatch and must remain
  // active even before `ActivateMiracleObject()`.
  partition_alloc::PartitionRoot* root =
      allocator_shim::internal::PartitionAllocMalloc::Allocator();
  auto* sanitized = new TestSanitizedObject();
  CHECK(sanitized);
  delete sanitized;
  CHECK(root->scheduler_loop_quarantine_for_sanitized_object_
            .IsQuarantinedForTesting(sanitized));

  // Activating on the main thread synchronously installs AdvancedChecks and
  // activates `kMain`.
  ActivateMiracleObject();
  CHECK_NE(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(IsCurrentThreadShimQuarantineActive());

  // Idempotent on repeat calls.
  ActivateMiracleObject();
  CHECK(IsCurrentThreadShimQuarantineActive());
  return 0;
}

MULTIPROCESS_TEST_MAIN(ActivateMiracleObjectPerThreadChild) {
  CommandLine::ForCurrentProcess()->AppendSwitchASCII("type", "renderer");
  test::ScopedFeatureList feature_list;
  InitQuarantineTestFeatures(feature_list, "browser-and-renderer",
                             kRendererLazyDefaultQuarantineConfigJson);
  test::TaskEnvironment task_environment;

  const allocator_shim::AllocatorDispatch* initial_dispatch =
      allocator_shim::GetCustomDispatchForTesting();
  PartitionAllocSupport* support = PartitionAllocSupport::Get();
  support->ReconfigureEarlyish("renderer");
  support->ReconfigureAfterFeatureListInit("renderer");

  CHECK_EQ(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(!IsCurrentThreadShimQuarantineActive());

  // Calling `ActivateMiracleObject()` on a worker thread synchronously installs
  // AdvancedChecks and activates that worker thread's branch, leaving the main
  // thread's lazy branch pending until activated on the main thread.
  Thread worker_thread("WorkerInitiator");
  CHECK(worker_thread.Start());
  WaitableEvent worker_done;
  worker_thread.task_runner()->PostTask(
      FROM_HERE, BindOnce(
                     [](const allocator_shim::AllocatorDispatch* initial,
                        WaitableEvent* done) {
                       CHECK(!IsCurrentThreadShimQuarantineActive());
                       ActivateMiracleObject();
                       CHECK_NE(allocator_shim::GetCustomDispatchForTesting(),
                                initial);
                       CHECK(IsCurrentThreadShimQuarantineActive());
                       done->Signal();
                     },
                     initial_dispatch, &worker_done));
  worker_done.Wait();
  worker_thread.Stop();

  // Main thread sees AdvancedChecks installed, but its own lazy branch stays
  // disabled until `ActivateMiracleObject()` is called on the main thread.
  CHECK_NE(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(!IsCurrentThreadShimQuarantineActive());

  ActivateMiracleObject();
  CHECK(IsCurrentThreadShimQuarantineActive());
  return 0;
}

MULTIPROCESS_TEST_MAIN(ActivateMiracleObjectEagerChild) {
  static constexpr char kConfigJson[] =
      R"({"*":{"amsc":{"enable-quarantine":true,)"
      R"("branch-capacity-in-bytes":524288}},"renderer":{"main":{)"
      R"("enable-quarantine":true}}})";
  CommandLine::ForCurrentProcess()->AppendSwitchASCII("type", "renderer");
  test::ScopedFeatureList feature_list;
  InitQuarantineTestFeatures(feature_list, "browser-and-renderer", kConfigJson);
  test::TaskEnvironment task_environment;

  const allocator_shim::AllocatorDispatch* initial_dispatch =
      allocator_shim::GetCustomDispatchForTesting();
  PartitionAllocSupport* support = PartitionAllocSupport::Get();
  support->ReconfigureEarlyish("renderer");
  support->ReconfigureAfterFeatureListInit("renderer");

  // Without `activate-lazily`, both AdvancedChecks and `kMain` quarantine are
  // active eagerly right after `ReconfigureAfterFeatureListInit()`.
  CHECK_NE(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(IsCurrentThreadShimQuarantineActive());
  return 0;
}

MULTIPROCESS_TEST_MAIN(ActivateMiracleObjectWithoutAdvancedChecksChild) {
  CommandLine::ForCurrentProcess()->AppendSwitchASCII("type", "renderer");
  test::ScopedFeatureList feature_list;
  InitQuarantineTestFeatures(feature_list, "browser-only",
                             kRendererLazyQuarantineConfigJson);
  test::TaskEnvironment task_environment;

  const allocator_shim::AllocatorDispatch* initial_dispatch =
      allocator_shim::GetCustomDispatchForTesting();
  PartitionAllocSupport* support = PartitionAllocSupport::Get();
  support->ReconfigureEarlyish("renderer");
  support->ReconfigureAfterFeatureListInit("renderer");

  // Without AdvancedChecks enabled for this process, `ActivateMiracleObject()`
  // takes the lock-free fast path and does not install AdvancedChecks.
  CHECK_EQ(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  ActivateMiracleObject();
  CHECK_EQ(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  return 0;
}

MULTIPROCESS_TEST_MAIN(ActivateMiracleObjectMixedEagerAndLazyChild) {
  static constexpr char kConfigJson[] =
      R"({"renderer":{"*":{"enable-quarantine":true},"main":{)"
      R"("enable-quarantine":true,"activate-lazily":true}}})";
  CommandLine::ForCurrentProcess()->AppendSwitchASCII("type", "renderer");
  test::ScopedFeatureList feature_list;
  InitQuarantineTestFeatures(feature_list, "browser-and-renderer", kConfigJson);
  test::TaskEnvironment task_environment;

  const allocator_shim::AllocatorDispatch* initial_dispatch =
      allocator_shim::GetCustomDispatchForTesting();
  PartitionAllocSupport* support = PartitionAllocSupport::Get();
  support->ReconfigureEarlyish("renderer");
  support->ReconfigureAfterFeatureListInit("renderer");

  // Because `*` is eager, AdvancedChecks is installed eagerly, while `kMain`
  // (`activate-lazily: true`) must still start disabled until activation.
  CHECK_NE(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(!IsCurrentThreadShimQuarantineActive());

  ActivateMiracleObject();
  CHECK(IsCurrentThreadShimQuarantineActive());
  return 0;
}

MULTIPROCESS_TEST_MAIN(ActivateMiracleObjectConcurrentChild) {
  CommandLine::ForCurrentProcess()->AppendSwitchASCII("type", "renderer");
  test::ScopedFeatureList feature_list;
  InitQuarantineTestFeatures(feature_list, "browser-and-renderer",
                             kRendererLazyDefaultQuarantineConfigJson);
  test::TaskEnvironment task_environment;

  const allocator_shim::AllocatorDispatch* initial_dispatch =
      allocator_shim::GetCustomDispatchForTesting();
  PartitionAllocSupport* support = PartitionAllocSupport::Get();
  support->ReconfigureEarlyish("renderer");
  support->ReconfigureAfterFeatureListInit("renderer");

  constexpr size_t kNumWorkers = 4;
  std::vector<std::unique_ptr<Thread>> workers;
  workers.reserve(kNumWorkers);
  std::atomic<size_t> ready_count{0};
  WaitableEvent all_ready;
  WaitableEvent start_event(WaitableEvent::ResetPolicy::MANUAL,
                            WaitableEvent::InitialState::NOT_SIGNALED);
  std::atomic<size_t> done_count{0};
  WaitableEvent all_done;

  for (size_t i = 0; i < kNumWorkers; ++i) {
    auto worker = std::make_unique<Thread>("ConcurrentWorker");
    CHECK(worker->Start());
    worker->task_runner()->PostTask(
        FROM_HERE,
        BindOnce(
            [](const allocator_shim::AllocatorDispatch* initial,
               std::atomic<size_t>* ready_count, WaitableEvent* all_ready,
               WaitableEvent* start_event, std::atomic<size_t>* done_count,
               WaitableEvent* all_done) {
              if (ready_count->fetch_add(1, std::memory_order_acq_rel) + 1 ==
                  kNumWorkers) {
                all_ready->Signal();
              }
              start_event->Wait();
              ActivateMiracleObject();
              CHECK_NE(allocator_shim::GetCustomDispatchForTesting(), initial);
              CHECK(IsCurrentThreadShimQuarantineActive());
              if (done_count->fetch_add(1, std::memory_order_acq_rel) + 1 ==
                  kNumWorkers) {
                all_done->Signal();
              }
            },
            initial_dispatch, &ready_count, &all_ready, &start_event,
            &done_count, &all_done));
    workers.push_back(std::move(worker));
  }

  all_ready.Wait();
  start_event.Signal();
  ActivateMiracleObject();
  all_done.Wait();
  for (auto& worker : workers) {
    worker->Stop();
  }

  CHECK_NE(allocator_shim::GetCustomDispatchForTesting(), initial_dispatch);
  CHECK(IsCurrentThreadShimQuarantineActive());
  return 0;
}

TEST(PartitionAllocSupportTest,
     IsSchedulerLoopQuarantineEnabled_HonorsCommandLineSwitch) {
  test::ScopedCommandLine scoped_command_line;
  test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kPartitionAllocWithAdvancedChecks,
        {{"enabled-processes", "browser-only"}}}},
      {features::kPartitionAllocSchedulerLoopQuarantine});

  EXPECT_FALSE(IsSchedulerLoopQuarantineEnabled(""));

  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kPartitionAllocSchedulerLoopQuarantine, "{}");
  EXPECT_TRUE(IsSchedulerLoopQuarantineEnabled(""));
  EXPECT_FALSE(IsSchedulerLoopQuarantineEnabled("renderer"));
}

TEST(PartitionAllocSupportTest,
     ActivateMiracleObject_BrowserMainThreadActivation) {
  RunQuarantineChildTest("ActivateMiracleObjectBrowserMainThreadChild");
}

TEST(PartitionAllocSupportTest,
     ActivateMiracleObject_BrowserWithActivateLazilyFalseActivatesEagerly) {
  RunQuarantineChildTest("ActivateMiracleObjectEagerBrowserChild");
}

TEST(PartitionAllocSupportTest, ActivateMiracleObject_MainThreadActivation) {
  RunQuarantineChildTest("ActivateMiracleObjectMainThreadChild");
}

TEST(PartitionAllocSupportTest,
     ActivateMiracleObject_PerThreadActivationOnWorkerAndMain) {
  RunQuarantineChildTest("ActivateMiracleObjectPerThreadChild");
}

TEST(PartitionAllocSupportTest,
     ActivateMiracleObject_WithoutActivateLazilyActivatesEagerly) {
  RunQuarantineChildTest("ActivateMiracleObjectEagerChild");
}

TEST(PartitionAllocSupportTest,
     ActivateMiracleObject_WithoutAdvancedChecksTakesFastPath) {
  RunQuarantineChildTest("ActivateMiracleObjectWithoutAdvancedChecksChild");
}

TEST(PartitionAllocSupportTest,
     ActivateMiracleObject_MixedEagerAndLazyDisablesMainUntilActivated) {
  RunQuarantineChildTest("ActivateMiracleObjectMixedEagerAndLazyChild");
}

TEST(PartitionAllocSupportTest,
     ActivateMiracleObject_ConcurrentMultiThreadedActivation) {
  RunQuarantineChildTest("ActivateMiracleObjectConcurrentChild");
}
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && !BUILDFLAG(IS_IOS) &&
        // !defined(ADDRESS_SANITIZER)

TEST(PartitionAllocSupportTest,
     ShouldAdjustSizeWhenInForeground_DisabledByFeature) {
  test::ScopedAmountOfPhysicalMemoryOverride memory_override(GiB(8));
  test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPartitionAllocAdjustSizeWhenInForeground);

  const bool result =
      features::ShouldAdjustPartitionAllocSizeWhenInForeground();

  EXPECT_FALSE(result);
}

TEST(PartitionAllocSupportTest,
     ShouldAdjustSizeWhenInForeground_EnabledOnHighRam) {
  test::ScopedAmountOfPhysicalMemoryOverride memory_override(GiB(8));
  test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPartitionAllocAdjustSizeWhenInForeground);

  const bool result =
      features::ShouldAdjustPartitionAllocSizeWhenInForeground();

#if BUILDFLAG(IS_ANDROID) && defined(ARCH_CPU_32_BITS)
  EXPECT_FALSE(result);
#else
  EXPECT_TRUE(result);
#endif
}

#if BUILDFLAG(IS_ANDROID) && !defined(ARCH_CPU_32_BITS)
TEST(PartitionAllocSupportTest,
     ShouldAdjustSizeWhenInForeground_GatedBelow8GbWithoutEnrollingTrial) {
  constexpr char kTrialName[] = "PartitionAllocForegroundRamGateTest";
  FieldTrial* trial = FieldTrialList::CreateFieldTrial(kTrialName, "Enabled");
  ASSERT_TRUE(trial);
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->RegisterFieldTrialOverride(
      features::kPartitionAllocAdjustSizeWhenInForeground.name,
      FeatureList::OVERRIDE_ENABLE_FEATURE, trial);
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  {
    test::ScopedAmountOfPhysicalMemoryOverride low_ram(
        ByteSize::FromByteSizeDelta(GiB(6.5) - MiB(1)));

    const bool below_threshold =
        features::ShouldAdjustPartitionAllocSizeWhenInForeground();

    EXPECT_FALSE(below_threshold);
    EXPECT_FALSE(FieldTrialList::IsTrialActive(kTrialName));
  }

  {
    test::ScopedAmountOfPhysicalMemoryOverride high_ram(GiB(6.5));

    const bool at_threshold =
        features::ShouldAdjustPartitionAllocSizeWhenInForeground();

    EXPECT_TRUE(at_threshold);
    EXPECT_TRUE(FieldTrialList::IsTrialActive(kTrialName));
  }
}
#endif  // BUILDFLAG(IS_ANDROID) && !defined(ARCH_CPU_32_BITS)

TEST(PartitionAllocSupportTest, BackgroundEmptySlotSpanRingSizeDefault) {
  const int size =
      features::kPartitionAllocBackgroundEmptySlotSpanRingSize.Get();

  EXPECT_EQ(size,
            BUILDFLAG(IS_ANDROID)
                ? partition_alloc::internal::SlotSpanRingMaxSize::kSmall
                : partition_alloc::internal::SlotSpanRingMaxSize::kMedium);
}

}  // namespace base::allocator
