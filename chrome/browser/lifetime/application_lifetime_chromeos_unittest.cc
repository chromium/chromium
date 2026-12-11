// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/application_lifetime_chromeos.h"

#include <string>

#include "ash/constants/ash_features.h"
#include "base/clang_profiling_buildflags.h"
#include "base/command_line.h"
#include "base/sanitizer_buildflags.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chromeos/ash/components/dbus/dbus_thread_manager.h"
#include "components/crash/core/common/crash_key.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_task_environment.h"
#include "partition_alloc/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
#include "base/allocator/partition_alloc_features.h"
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

namespace chrome {

class ApplicationLifetimeChromeosTest : public testing::Test {
 protected:
  void SetUp() override {
    crash_reporter::InitializeCrashKeysForTesting();
    browser_shutdown::ResetShutdownGlobalsForTesting();
  }

  void TearDown() override {
    browser_shutdown::ResetShutdownGlobalsForTesting();
    crash_reporter::ResetCrashKeysForTesting();
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(ApplicationLifetimeChromeosTest, NoUpdateIfDbusIsNotInitialized) {
  ASSERT_FALSE(ash::DBusThreadManager::IsInitialized());
  EXPECT_FALSE(UpdatePending());
}

TEST_F(ApplicationLifetimeChromeosTest,
       SetShutdownPhaseRecordsMetricsAndCrashKey) {
  base::HistogramTester histogram_tester;

  using browser_shutdown::ShutdownPhase;
  EXPECT_EQ(browser_shutdown::GetShutdownPhaseForTesting(),
            ShutdownPhase::kNotStarted);
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-phase"), "");
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-elapsed-ms"), "");

  struct Step {
    ShutdownPhase phase;
    const char* crash_key;
    const char* completed_histogram;
  };
  constexpr Step kSteps[] = {
      {ShutdownPhase::kClosingBrowsers, "closing-browsers", nullptr},
      {ShutdownPhase::kAshPreShell, "ash-pre-shell",
       "Shutdown.ChromeOS.PhaseDuration.ClosingBrowsers"},
      {ShutdownPhase::kAshShell, "ash-shell",
       "Shutdown.ChromeOS.PhaseDuration.AshPreShell"},
      {ShutdownPhase::kBrowserProcess, "browser-process",
       "Shutdown.ChromeOS.PhaseDuration.AshShell"},
      {ShutdownPhase::kAshPostProfile, "ash-post-profile",
       "Shutdown.ChromeOS.PhaseDuration.BrowserProcess"},
      {ShutdownPhase::kStoppingThreads, "stopping-threads",
       "Shutdown.ChromeOS.PhaseDuration.AshPostProfile"},
      {ShutdownPhase::kPostDestroyThreads, "post-destroy-threads",
       "Shutdown.ChromeOS.PhaseDuration.StoppingThreads"},
      {ShutdownPhase::kDone, "done",
       "Shutdown.ChromeOS.PhaseDuration.PostDestroyThreads"},
  };

  for (const Step& step : kSteps) {
    browser_shutdown::SetShutdownPhase(step.phase);
    EXPECT_EQ(browser_shutdown::GetShutdownPhaseForTesting(), step.phase);
    EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-phase"),
              step.crash_key);
    const std::string elapsed_ms =
        crash_reporter::GetCrashKeyValue("cros-shutdown-elapsed-ms");
    EXPECT_FALSE(elapsed_ms.empty());
    if (step.phase == ShutdownPhase::kClosingBrowsers) {
      EXPECT_EQ(elapsed_ms, "0");
    } else {
      EXPECT_NE(elapsed_ms, "0");
    }
    if (step.completed_histogram) {
      histogram_tester.ExpectTotalCount(step.completed_histogram, 1);
    }
    task_environment_.FastForwardBy(base::Milliseconds(10));
  }

  browser_shutdown::ResetShutdownGlobalsForTesting();
  EXPECT_EQ(browser_shutdown::GetShutdownPhaseForTesting(),
            ShutdownPhase::kNotStarted);
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-phase"), "");
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-elapsed-ms"), "");
}

TEST_F(ApplicationLifetimeChromeosTest,
       SetShutdownTriggerPreservesFirstTrigger) {
  using browser_shutdown::ShutdownTrigger;
  EXPECT_EQ(browser_shutdown::GetShutdownTriggerForTesting(),
            ShutdownTrigger::kNotSet);
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-trigger"), "");

  browser_shutdown::SetShutdownTrigger(ShutdownTrigger::kLogout);
  EXPECT_EQ(browser_shutdown::GetShutdownTriggerForTesting(),
            ShutdownTrigger::kLogout);
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-trigger"),
            "logout");

  // Follow-up SIGTERM during logout must not overwrite the logout trigger.
  browser_shutdown::SetShutdownTrigger(ShutdownTrigger::kSigterm);
  EXPECT_EQ(browser_shutdown::GetShutdownTriggerForTesting(),
            ShutdownTrigger::kLogout);
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-trigger"),
            "logout");

  browser_shutdown::ResetShutdownGlobalsForTesting();
  EXPECT_EQ(browser_shutdown::GetShutdownTriggerForTesting(),
            ShutdownTrigger::kNotSet);
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-trigger"), "");

  browser_shutdown::SetShutdownTrigger(ShutdownTrigger::kRestartFlags);
  EXPECT_EQ(browser_shutdown::GetShutdownTriggerForTesting(),
            ShutdownTrigger::kRestartFlags);
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-trigger"),
            "restart-flags");

  browser_shutdown::ResetShutdownGlobalsForTesting();
  browser_shutdown::SetShutdownTrigger(ShutdownTrigger::kSigterm);
  EXPECT_EQ(browser_shutdown::GetShutdownTriggerForTesting(),
            ShutdownTrigger::kSigterm);
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-trigger"),
            "sigterm");
}

TEST_F(ApplicationLifetimeChromeosTest,
       OnShutdownStartingRecordsTriggerAndCounts) {
  base::HistogramTester histogram_tester;

  browser_shutdown::OnShutdownStarting(
      browser_shutdown::ShutdownType::kEndSession);
  EXPECT_EQ(browser_shutdown::GetShutdownTriggerForTesting(),
            browser_shutdown::ShutdownTrigger::kOther);
  EXPECT_EQ(crash_reporter::GetCrashKeyValue("cros-shutdown-trigger"), "other");
  histogram_tester.ExpectUniqueSample("Shutdown.ChromeOS.TabsAtShutdown", 0, 1);
  histogram_tester.ExpectUniqueSample("Shutdown.ChromeOS.RenderersAtShutdown",
                                      0, 1);
}

TEST_F(ApplicationLifetimeChromeosTest, ShouldTerminateAtShutdownDone) {
#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  base::test::ScopedFeatureList disable_dangling;
  disable_dangling.InitAndDisableFeature(
      base::features::kPartitionAllocDanglingPtr);
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

  const base::CommandLine command_line(base::CommandLine::NO_PROGRAM);

  // False before shutdown has started.
  EXPECT_FALSE(browser_shutdown::ShouldTerminateAtShutdownDone(
      /*is_integration_test=*/false, content::RESULT_CODE_NORMAL_EXIT,
      command_line));

  browser_shutdown::OnShutdownStarting(
      browser_shutdown::ShutdownType::kEndSession);

  // False for integration tests, test switches, or non-normal exit codes.
  EXPECT_FALSE(browser_shutdown::ShouldTerminateAtShutdownDone(
      /*is_integration_test=*/true, content::RESULT_CODE_NORMAL_EXIT,
      command_line));
  EXPECT_FALSE(browser_shutdown::ShouldTerminateAtShutdownDone(
      /*is_integration_test=*/false, content::RESULT_CODE_KILLED,
      command_line));

  base::CommandLine test_command_line(base::CommandLine::NO_PROGRAM);
  test_command_line.AppendSwitchASCII(switches::kTestType, "browser");
  EXPECT_FALSE(browser_shutdown::ShouldTerminateAtShutdownDone(
      /*is_integration_test=*/false, content::RESULT_CODE_NORMAL_EXIT,
      test_command_line));

  {
    base::test::ScopedFeatureList disable_exit;
    disable_exit.InitAndDisableFeature(ash::features::kExitAtShutdownDone);
    EXPECT_FALSE(browser_shutdown::ShouldTerminateAtShutdownDone(
        /*is_integration_test=*/false, content::RESULT_CODE_NORMAL_EXIT,
        command_line));
  }

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  {
    base::test::ScopedFeatureList enable_dangling;
    enable_dangling.InitAndEnableFeature(
        base::features::kPartitionAllocDanglingPtr);
    EXPECT_FALSE(browser_shutdown::ShouldTerminateAtShutdownDone(
        /*is_integration_test=*/false, content::RESULT_CODE_NORMAL_EXIT,
        command_line));
  }
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

  EXPECT_EQ(browser_shutdown::ShouldTerminateAtShutdownDone(
                /*is_integration_test=*/false, content::RESULT_CODE_NORMAL_EXIT,
                command_line),
            !BUILDFLAG(USING_SANITIZER) && !BUILDFLAG(USE_CLANG_COVERAGE));
}

}  // namespace chrome
