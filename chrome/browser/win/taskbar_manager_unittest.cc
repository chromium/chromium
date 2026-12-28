// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/win/taskbar_manager.h"

#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/base_paths_win.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions_win.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/single_thread_task_runner_thread_mode.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_os_info_override_win.h"
#include "base/test/scoped_path_override.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_reg_util_win.h"
#include "base/threading/platform_thread.h"
#include "base/win/com_init_util.h"
#include "base/win/registry.h"
#include "base/win/scoped_co_mem.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/shortcut.h"
#include "base/win/windows_version.h"
#include "chrome/installer/util/install_util.h"
#include "chrome/installer/util/shell_util.h"
#include "chrome/installer/util/taskbar_util.h"
#include "chrome/installer/util/util_constants.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

// Because accessing limited access features requires adding a resource
// to the .rc file, and tests don't have .rc files, all we can test
// is that requesting taskbar operations calls the callback with the
// kFeatureNotAvailable failure result.

static constexpr char kShouldPinResultMetric[] =
    "Windows.ShouldPinToTaskbarResult";
static constexpr char kInfobarShouldPinResultMetric[] =
    "Windows.ShouldPinToTaskbarResult.PinToTaskbarInfoBar";
static constexpr char kSettingsShouldPinResultMetric[] =
    "Windows.ShouldPinToTaskbarResult.SettingsPage";
static constexpr char kPinResultMetric[] = "Windows.TaskbarPinResult";
static constexpr char kInfobarPinResultMetric[] =
    "Windows.TaskbarPinResult.PinToTaskbarInfoBar";
static constexpr char kSettingsPinResultMetric[] =
    "Windows.TaskbarPinResult.SettingsPage";

namespace {

// Number of pin flows the concurrency tests request at the same time.
constexpr int kConcurrentFlowCount = 8;

std::wstring AppUserModelIdForFlow(int index) {
  return L"Chromium.TaskbarManagerTest." + base::NumberToWString(index);
}

// Returns the process-wide App User Model ID, or an empty string if none is
// set.
std::wstring GetProcessAppUserModelId() {
  base::win::ScopedCoMem<wchar_t> app_user_model_id;
  if (FAILED(::GetCurrentProcessExplicitAppUserModelID(&app_user_model_id))) {
    return std::wstring();
  }
  return std::wstring(app_user_model_id.get());
}

}  // namespace

class TaskbarManagerTest : public testing::Test {
 public:
  void TearDown() override {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    EXPECT_FALSE(browser_util::internal::HasActivePinTaskRunnerForTesting());
  }

  void OnCanPinToTaskbarResult(bool result) {
    result_ = result;
    got_result_.Quit();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  bool result_ = false;
  base::RunLoop got_result_;
  base::HistogramTester histogram_tester_;
};

TEST_F(TaskbarManagerTest, ShouldOfferToPin) {
  browser_util::ShouldOfferToPin(
      ShellUtil::GetBrowserModelId(/*is_per_user_install=*/true),
      browser_util::PinAppToTaskbarChannel::kPinToTaskbarInfoBar,
      /*check_if_profiles_pinned=*/false,
      base::BindOnce(&TaskbarManagerTest::OnCanPinToTaskbarResult,
                     base::Unretained(this)));

  got_result_.Run();
  EXPECT_FALSE(result_);
  int expected_bucket_count =
      browser_util::PinLimitedAccessFeatureAvailable() ? 0 : 1;
  histogram_tester_.ExpectBucketCount(
      kShouldPinResultMetric,
      browser_util::PinResultMetric::kFeatureNotAvailable,
      expected_bucket_count);
  histogram_tester_.ExpectBucketCount(
      kInfobarShouldPinResultMetric,
      browser_util::PinResultMetric::kFeatureNotAvailable,
      expected_bucket_count);
  histogram_tester_.ExpectBucketCount(
      kSettingsShouldPinResultMetric,
      browser_util::PinResultMetric::kFeatureNotAvailable, 0);
}

TEST_F(TaskbarManagerTest, PinToTaskbar) {
  browser_util::PinAppToTaskbar(
      ShellUtil::GetBrowserModelId(/*is_per_user_install=*/true),
      browser_util::PinAppToTaskbarChannel::kSettingsPage,
      base::BindOnce(&TaskbarManagerTest::OnCanPinToTaskbarResult,
                     base::Unretained(this)));

  got_result_.Run();
  int expected_bucket_count =
      browser_util::PinLimitedAccessFeatureAvailable() ? 0 : 1;
  histogram_tester_.ExpectBucketCount(
      kPinResultMetric, browser_util::PinResultMetric::kFeatureNotAvailable,
      expected_bucket_count);
  histogram_tester_.ExpectBucketCount(
      kInfobarPinResultMetric,
      browser_util::PinResultMetric::kFeatureNotAvailable, 0);
  histogram_tester_.ExpectBucketCount(
      kSettingsPinResultMetric,
      browser_util::PinResultMetric::kFeatureNotAvailable,
      expected_bucket_count);
  EXPECT_FALSE(result_);
}

// With the fallback enabled on Windows 10, a missing Limited Access Feature no
// longer ends the flow; `IPinnedList3` is consulted instead. The test binary
// has no Start Menu shortcut, so the fallback reports that pinning is not
// allowed, and it never reaches the step that would actually pin anything.
TEST_F(TaskbarManagerTest, FallbackUsedForBrowserOnWin10) {
  if (browser_util::PinLimitedAccessFeatureAvailable()) {
    GTEST_SKIP() << "The fallback only runs when the feature is unavailable.";
  }
  base::test::ScopedFeatureList feature_list(
      browser_util::kWin10TaskbarPinFallback);

  browser_util::ShouldOfferToPin(
      ShellUtil::GetBrowserModelId(InstallUtil::IsPerUserInstall()),
      browser_util::PinAppToTaskbarChannel::kPinToTaskbarInfoBar,
      /*check_if_profiles_pinned=*/false,
      base::BindOnce(&TaskbarManagerTest::OnCanPinToTaskbarResult,
                     base::Unretained(this)));

  got_result_.Run();
  EXPECT_FALSE(result_);
  const bool fallback_supported =
      base::win::GetVersion() < base::win::Version::WIN11 &&
      CanPinShortcutToTaskbar();
  histogram_tester_.ExpectUniqueSample(
      kShouldPinResultMetric,
      fallback_supported ? browser_util::PinResultMetric::kPinningNotAllowed
                         : browser_util::PinResultMetric::kFeatureNotAvailable,
      1);
}

// The fallback can only pin the browser's own shortcut, so requests for any
// other App User Model ID, such as a web app's, must not use it.
TEST_F(TaskbarManagerTest, FallbackNotUsedForOtherAppUserModelIds) {
  if (browser_util::PinLimitedAccessFeatureAvailable()) {
    GTEST_SKIP() << "The fallback only runs when the feature is unavailable.";
  }
  base::test::ScopedFeatureList feature_list(
      browser_util::kWin10TaskbarPinFallback);

  browser_util::ShouldOfferToPin(
      L"Chromium.TaskbarManagerTest.WebApp",
      browser_util::PinAppToTaskbarChannel::kPinWebApp,
      /*check_if_profiles_pinned=*/false,
      base::BindOnce(&TaskbarManagerTest::OnCanPinToTaskbarResult,
                     base::Unretained(this)));

  got_result_.Run();
  EXPECT_FALSE(result_);
  histogram_tester_.ExpectUniqueSample(
      kShouldPinResultMetric,
      browser_util::PinResultMetric::kFeatureNotAvailable, 1);
}

// Most of a pin flow now runs on a background sequence, and a flow that bails
// out early (as it does here, because the limited access feature is not
// available in tests) produces its result there. Callers such as the default
// browser infobar touch UI from the result callback, so it must still be
// delivered on the sequence that requested the pin.
TEST_F(TaskbarManagerTest, ResultCallbackRunsOnCallingUIThread) {
  bool ran_on_ui_thread = false;

  browser_util::ShouldOfferToPin(
      ShellUtil::GetBrowserModelId(/*is_per_user_install=*/true),
      browser_util::PinAppToTaskbarChannel::kPinToTaskbarInfoBar,
      /*check_if_profiles_pinned=*/false, base::BindLambdaForTesting([&](bool) {
        ran_on_ui_thread =
            content::BrowserThread::CurrentlyOn(content::BrowserThread::UI);
        got_result_.Quit();
      }));

  got_result_.Run();
  EXPECT_TRUE(ran_on_ui_thread);
}

// The same contract holds for callers that are not on the UI thread: the result
// goes back to the calling sequence, not to the pin sequence or the UI thread.
TEST_F(TaskbarManagerTest, ResultCallbackRunsOnCallingBackgroundSequence) {
  auto calling_task_runner = base::ThreadPool::CreateSequencedTaskRunner({});
  bool ran_on_calling_sequence = false;

  calling_task_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&, calling_task_runner,
                                             quit = got_result_.QuitClosure()] {
        browser_util::ShouldOfferToPin(
            ShellUtil::GetBrowserModelId(/*is_per_user_install=*/true),
            browser_util::PinAppToTaskbarChannel::kPinToTaskbarInfoBar,
            /*check_if_profiles_pinned=*/false,
            base::BindLambdaForTesting([&, calling_task_runner, quit](bool) {
              ran_on_calling_sequence =
                  calling_task_runner->RunsTasksInCurrentSequence();
              quit.Run();
            }));
      }));

  got_result_.Run();
  EXPECT_TRUE(ran_on_calling_sequence);
}

// `IsAnyProfilePinnedToTaskbar()` should return false when no Chrome profile is
// pinned, or when searching for pinned profiles fails.
TEST_F(TaskbarManagerTest, IsAnyProfilePinnedToTaskbar) {
  base::win::ScopedCOMInitializer com_initializer;
  ASSERT_TRUE(com_initializer.Succeeded());

  // Set taskbar shortcut folder paths to temp folders so checking for pinned
  // profiles returns "not pinned".
  base::ScopedPathOverride taskbar_override(base::DIR_TASKBAR_PINS);
  base::ScopedPathOverride implicit_override(base::DIR_IMPLICIT_APP_SHORTCUTS);
  EXPECT_FALSE(browser_util::internal::IsAnyProfilePinnedToTaskbar());

  // Set taskbar shortcut folder paths to empty paths so checking for pinned
  // profiles fails.
  base::ScopedPathOverride empty_taskbar_override(base::DIR_TASKBAR_PINS,
                                                  base::FilePath(),
                                                  /*should_skip_check=*/true);
  base::ScopedPathOverride empty_implicit_override(
      base::DIR_IMPLICIT_APP_SHORTCUTS, base::FilePath(),
      /*should_skip_check=*/true);
  EXPECT_FALSE(browser_util::internal::IsAnyProfilePinnedToTaskbar());
}

// Tests for how taskbar pinning handles the process-wide App User Model ID
// (AUMI). `::SetCurrentProcessExplicitAppUserModelID()` replaces a string owned
// by the shell without any internal synchronization, so overlapping calls from
// two threads corrupt the process heap. Pin flows must therefore be serialized,
// and a flow must never observe another flow's AUMI.
class TaskbarManagerAppUserModelIdTest : public testing::Test {
 public:
  void TearDown() override {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    EXPECT_FALSE(browser_util::internal::HasActivePinTaskRunnerForTesting());
    ::SetCurrentProcessExplicitAppUserModelID(L"");
  }

  // Requests a pin flow that behaves like a real one: it holds the process AUMI
  // across a hop to the UI thread and back before releasing it.
  void RequestFlow(int index) {
    browser_util::internal::RunWithProcessAppUserModelId(
        AppUserModelIdForFlow(index),
        base::BindOnce(&TaskbarManagerAppUserModelIdTest::OnFlowStarted,
                       base::Unretained(this), index));
  }

  // Runs on the pin sequence once flow `index` owns the process AUMI.
  void OnFlowStarted(int index, base::ScopedClosureRunner release) {
    running_flows_.fetch_add(1);
    RecordObservation(index);

    // Keep owning the AUMI across a round trip to the UI thread, the way the
    // real flow does while `RequestPinCurrentAppAsync()` is pending. The reply
    // runs back on the pin sequence.
    content::GetUIThreadTaskRunner({})->PostTaskAndReply(
        FROM_HERE, base::DoNothing(),
        base::BindOnce(&TaskbarManagerAppUserModelIdTest::OnFlowFinished,
                       base::Unretained(this), index, std::move(release)));
  }

  void OnFlowFinished(int index, base::ScopedClosureRunner release) {
    RecordObservation(index);
    running_flows_.fetch_sub(1);

    // Hand the AUMI to the next queued flow. The release hops back to this
    // sequence, so the task posted below is ordered after it and only reports
    // the flow as done once the AUMI has actually been handed over.
    release.RunAndReset();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&TaskbarManagerAppUserModelIdTest::OnFlowReleased,
                       base::Unretained(this)));
  }

  void OnFlowReleased() {
    finished_flows_.fetch_add(1);
    flow_done_.Run();
  }

  // Records what flow `index` sees while it is supposed to exclusively own the
  // process AUMI.
  void RecordObservation(int index) {
    max_running_flows_.store(
        std::max(max_running_flows_.load(), running_flows_.load()));
    if (GetProcessAppUserModelId() != AppUserModelIdForFlow(index)) {
      unexpected_app_user_model_ids_.fetch_add(1);
    }
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;

  // Run on the pin sequence once a flow has released the AUMI.
  base::RepeatingClosure flow_done_;

  std::atomic<int> running_flows_{0};
  std::atomic<int> max_running_flows_{0};
  std::atomic<int> finished_flows_{0};
  std::atomic<int> unexpected_app_user_model_ids_{0};
};

// Regression test for the heap corruption that caused the original fix for
// crbug.com/522868206 to be reverted: pin flows used to update the process AUMI
// from whichever thread they happened to be running on, so two overlapping
// flows could call `::SetCurrentProcessExplicitAppUserModelID()` concurrently.
// Requesting many flows at once from several threads must serialize them.
TEST_F(TaskbarManagerAppUserModelIdTest, ConcurrentFlowsNeverOverlap) {
  base::RunLoop run_loop;
  flow_done_ =
      base::BarrierClosure(kConcurrentFlowCount, run_loop.QuitClosure());

  // Request the flows from the thread pool so that they really do race with
  // each other and with the pin sequence.
  for (int i = 0; i < kConcurrentFlowCount; ++i) {
    base::ThreadPool::PostTask(
        FROM_HERE,
        base::BindOnce(&TaskbarManagerAppUserModelIdTest::RequestFlow,
                       base::Unretained(this), i));
  }

  run_loop.Run();

  EXPECT_EQ(kConcurrentFlowCount, finished_flows_.load());
  // Two flows owning the AUMI at once is what corrupts the heap.
  EXPECT_EQ(1, max_running_flows_.load());
  // A flow must never see an AUMI set by another flow.
  EXPECT_EQ(0, unexpected_app_user_model_ids_.load());
  // The AUMI is restored once every flow is done.
  EXPECT_TRUE(GetProcessAppUserModelId().empty());
}

// The same, but with all the flows requested from the pin sequence itself,
// which exercises the queueing path directly.
TEST_F(TaskbarManagerAppUserModelIdTest, QueuedFlowsRunOneAtATime) {
  base::RunLoop run_loop;
  flow_done_ =
      base::BarrierClosure(kConcurrentFlowCount, run_loop.QuitClosure());

  for (int i = 0; i < kConcurrentFlowCount; ++i) {
    RequestFlow(i);
  }

  run_loop.Run();

  EXPECT_EQ(kConcurrentFlowCount, finished_flows_.load());
  EXPECT_EQ(1, max_running_flows_.load());
  EXPECT_EQ(0, unexpected_app_user_model_ids_.load());
  EXPECT_TRUE(GetProcessAppUserModelId().empty());
}

// A flow that drops its release runner without doing anything must still clear
// the process AUMI and hand it to the next flow, rather than stalling every
// subsequent pin request. The second flow only runs at all if the first flow's
// dropped runner released the AUMI.
TEST_F(TaskbarManagerAppUserModelIdTest, DroppedFlowReleasesAppUserModelId) {
  base::RunLoop run_loop;
  base::RepeatingClosure quit = run_loop.QuitClosure();
  std::wstring first_observed;
  std::wstring second_observed;

  browser_util::internal::RunWithProcessAppUserModelId(
      AppUserModelIdForFlow(0),
      base::BindLambdaForTesting([&](base::ScopedClosureRunner release) {
        first_observed = GetProcessAppUserModelId();
        // `release` is dropped as soon as this returns.
      }));
  browser_util::internal::RunWithProcessAppUserModelId(
      AppUserModelIdForFlow(1),
      base::BindLambdaForTesting([&](base::ScopedClosureRunner release) {
        second_observed = GetProcessAppUserModelId();
        // Release explicitly and quit from a task ordered after the release, so
        // that the AUMI is known to be cleared once `Run()` returns.
        release.RunAndReset();
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                                 quit);
      }));

  run_loop.Run();

  EXPECT_EQ(AppUserModelIdForFlow(0), first_observed);
  EXPECT_EQ(AppUserModelIdForFlow(1), second_observed);
  EXPECT_TRUE(GetProcessAppUserModelId().empty());
}

// Shell COM objects used on the pin sequence (such as `CLSID_TaskbandPin` /
// `IPinnedList3` and `IShellLink`) require a single-threaded apartment, so pin
// flows must run in a COM STA.
TEST_F(TaskbarManagerAppUserModelIdTest, FlowRunsInComSingleThreadedApartment) {
  base::RunLoop run_loop;
  // `RunLoop::QuitClosure()` checks that it is created on `run_loop`'s owning
  // sequence (though invoking the returned closure is thread-safe).
  base::OnceClosure quit = run_loop.QuitClosure();
  APTTYPE apartment_type = APTTYPE_CURRENT;
  APTTYPEQUALIFIER apartment_qualifier = APTTYPEQUALIFIER_NONE;
  HRESULT hr = E_FAIL;

  browser_util::internal::RunWithProcessAppUserModelId(
      AppUserModelIdForFlow(0),
      base::BindLambdaForTesting([&](base::ScopedClosureRunner release) {
        hr = ::CoGetApartmentType(&apartment_type, &apartment_qualifier);
        // `release.RunAndReset()` posts `ReleaseProcessAppUserModelId()` to the
        // pin sequence (`GetCurrentDefault()`). Post `quit` after it on the
        // same sequence so the AUMI is cleared before `run_loop.Run()` returns.
        release.RunAndReset();
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, std::move(quit));
      }));

  run_loop.Run();

  ASSERT_EQ(S_OK, hr);
  EXPECT_EQ(APTTYPE_STA, apartment_type);
  EXPECT_TRUE(GetProcessAppUserModelId().empty());
}

// Pin flows must run on a dedicated COM STA thread rather than a shared one.
// Otherwise, when `kUseUtilityThreadGroup` is disabled, a `SHARED`
// `USER_VISIBLE` COM STA runner shares the same thread as `shell_integration`'s
// `SHARED` `USER_BLOCKING` COM STA runner, allowing `SetAsDefault` (which opens
// Windows Settings and steals foreground focus) to preempt
// `IsPinningAllowed()` and make it return false.
TEST_F(TaskbarManagerAppUserModelIdTest, FlowUsesDedicatedComStaThread) {
  auto get_thread_id =
      [](const scoped_refptr<base::SingleThreadTaskRunner>& runner) {
        base::test::TestFuture<base::PlatformThreadId> future;
        runner->PostTaskAndReplyWithResult(
            FROM_HERE, base::BindOnce(&base::PlatformThread::CurrentId),
            future.GetCallback());
        return future.Get();
      };

  const scoped_refptr<base::SingleThreadTaskRunner>
      shared_user_blocking_runner = base::ThreadPool::CreateCOMSTATaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
          base::SingleThreadTaskRunnerThreadMode::SHARED);
  const scoped_refptr<base::SingleThreadTaskRunner> shared_user_visible_runner =
      base::ThreadPool::CreateCOMSTATaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          base::SingleThreadTaskRunnerThreadMode::SHARED);

  const base::PlatformThreadId shared_user_blocking_thread_id =
      get_thread_id(shared_user_blocking_runner);
  const base::PlatformThreadId shared_user_visible_thread_id =
      get_thread_id(shared_user_visible_runner);

  base::test::TestFuture<base::PlatformThreadId, base::win::ComApartmentType>
      pin_thread_future;

  browser_util::internal::RunWithProcessAppUserModelId(
      AppUserModelIdForFlow(0),
      base::BindOnce(
          [](base::OnceCallback<void(base::PlatformThreadId,
                                     base::win::ComApartmentType)> done,
             base::ScopedClosureRunner release) {
            const base::PlatformThreadId thread_id =
                base::PlatformThread::CurrentId();
            const base::win::ComApartmentType apartment =
                base::win::GetComApartmentTypeForThread();
            // `release.RunAndReset()` posts `ReleaseProcessAppUserModelId()` to
            // the pin sequence (`GetCurrentDefault()`). Queue `done` after it
            // on the same sequence so the AUMI is cleared before `Get()`
            // returns.
            release.RunAndReset();
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE,
                base::BindOnce(std::move(done), thread_id, apartment));
          },
          pin_thread_future.GetSequenceBoundCallback()));

  const auto [pin_thread_id, apartment] = pin_thread_future.Get();
  ASSERT_NE(base::kInvalidThreadId, pin_thread_id);
  EXPECT_EQ(base::win::ComApartmentType::STA, apartment);
  EXPECT_NE(shared_user_blocking_thread_id, pin_thread_id);
  EXPECT_NE(shared_user_visible_thread_id, pin_thread_id);
  EXPECT_TRUE(GetProcessAppUserModelId().empty());
}

// The dedicated COM STA runner is created on demand and released once all
// in-flight pin flows finish so no idle OS thread is kept alive permanently.
TEST_F(TaskbarManagerAppUserModelIdTest,
       DedicatedRunnerReleasedWhenIdleAndRecreated) {
  EXPECT_FALSE(browser_util::internal::HasActivePinTaskRunnerForTesting());

  // Start a flow and retain its release runner on the test thread.
  base::test::TestFuture<base::ScopedClosureRunner> release_future;
  browser_util::internal::RunWithProcessAppUserModelId(
      AppUserModelIdForFlow(0), release_future.GetSequenceBoundCallback());

  base::ScopedClosureRunner release = release_future.Take();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_TRUE(browser_util::internal::HasActivePinTaskRunnerForTesting());
  EXPECT_EQ(AppUserModelIdForFlow(0), GetProcessAppUserModelId());

  // Releasing the AUMI drops the dedicated runner once the release task
  // finishes on the thread pool.
  release.RunAndReset();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(browser_util::internal::HasActivePinTaskRunnerForTesting());
  EXPECT_TRUE(GetProcessAppUserModelId().empty());

  // A subsequent flow after idle cleanly spins up a fresh dedicated COM STA
  // runner and releases it again upon completion.
  base::test::TestFuture<base::win::ComApartmentType> second_flow_future;
  browser_util::internal::RunWithProcessAppUserModelId(
      AppUserModelIdForFlow(1),
      base::BindOnce(
          [](base::OnceCallback<void(base::win::ComApartmentType)> done,
             base::ScopedClosureRunner next_release) {
            EXPECT_TRUE(
                browser_util::internal::HasActivePinTaskRunnerForTesting());
            EXPECT_EQ(AppUserModelIdForFlow(1), GetProcessAppUserModelId());
            const base::win::ComApartmentType apartment =
                base::win::GetComApartmentTypeForThread();
            // Queue `done` behind `next_release`'s asynchronous cleanup on the
            // pin sequence so the AUMI is cleared before `Get()` returns.
            next_release.RunAndReset();
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::BindOnce(std::move(done), apartment));
          },
          second_flow_future.GetSequenceBoundCallback()));

  EXPECT_EQ(base::win::ComApartmentType::STA, second_flow_future.Get());
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(browser_util::internal::HasActivePinTaskRunnerForTesting());
  EXPECT_TRUE(GetProcessAppUserModelId().empty());
}

// When `ThreadPool` rejects a task during shutdown,
// `PooledSingleThreadTaskRunner::PostTask()` intentionally leaks the closure
// rather than destroying it. `PinTaskRunnerManager` must still release its
// lease so no stale task runner is retained.
//
// Uses a `MAIN_THREAD_ONLY` `TaskEnvironment` with a manually managed
// `ThreadPoolInstance` so `Shutdown()` can be called directly without
// `~TaskEnvironment()` shutting the pool down twice.
TEST(TaskbarManagerShutdownTest, RejectedPostTaskDuringShutdownReleasesLease) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::UI,
      base::test::TaskEnvironment::ThreadingMode::MAIN_THREAD_ONLY);
  base::ThreadPoolInstance::CreateAndStartWithDefaultParams(
      "TaskbarManagerShutdownTest");

  EXPECT_FALSE(browser_util::internal::HasActivePinTaskRunnerForTesting());

  base::ThreadPoolInstance::Get()->Shutdown();

  // `PostTask()` rejects the task during shutdown before `StartPinFlow()` sets
  // `g_app_user_model_id_owned`.
  browser_util::internal::RunWithProcessAppUserModelId(AppUserModelIdForFlow(0),
                                                       base::DoNothing());
  EXPECT_FALSE(browser_util::internal::HasActivePinTaskRunnerForTesting());

  base::ThreadPoolInstance::Get()->JoinForTesting();
  base::ThreadPoolInstance::Set(nullptr);
}

// The public entry points must tolerate overlapping requests: every request has
// to complete. `ShouldOfferToPin()` is used rather than `PinAppToTaskbar()`
// because it never reaches `RequestPinCurrentAppAsync()`, which would show a
// dialog on machines where the limited access feature is unlocked.
TEST_F(TaskbarManagerAppUserModelIdTest, ConcurrentPublicRequestsAllComplete) {
  base::RunLoop run_loop;
  base::RepeatingClosure got_result =
      base::BarrierClosure(kConcurrentFlowCount, run_loop.QuitClosure());
  int results = 0;
  auto count_result = base::BindLambdaForTesting([&](bool) {
    ++results;
    got_result.Run();
  });

  for (int i = 0; i < kConcurrentFlowCount; ++i) {
    browser_util::ShouldOfferToPin(
        ShellUtil::GetBrowserModelId(/*is_per_user_install=*/true),
        browser_util::PinAppToTaskbarChannel::kPinToTaskbarInfoBar,
        /*check_if_profiles_pinned=*/false, count_result);
  }

  run_loop.Run();

  EXPECT_EQ(kConcurrentFlowCount, results);
}

// Base fixture for hermetic `IPinnedList3` fallback tests on any host. The OS
// version is faked as Windows 10 21H1 so the fallback is eligible even on
// Windows 11 bots, the Start Menu and Desktop directories and the policy
// registry hives are redirected, and `SetCanPinToTaskbarDelegate()` blocks the
// real `IPinnedList3::Modify()` so nothing is ever pinned to the host's
// taskbar.
class TaskbarManagerWin10PinnedList3TestBase : public testing::Test {
 public:
  explicit TaskbarManagerWin10PinnedList3TestBase(
      const base::Feature& enabled_feature)
      : feature_list_(enabled_feature) {}

  void SetUp() override {
    ASSERT_TRUE(com_initializer_.Succeeded());
    ASSERT_NO_FATAL_FAILURE(
        registry_override_.OverrideRegistry(HKEY_CURRENT_USER));
    ASSERT_NO_FATAL_FAILURE(
        registry_override_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    SetCanPinToTaskbarDelegate(&BlockPinning);

    app_user_model_id_ =
        ShellUtil::GetBrowserModelId(InstallUtil::IsPerUserInstall());
    exe_path_ = base::PathService::CheckedGet(base::FILE_EXE);
    base::FilePath start_menu;
    ASSERT_TRUE(base::PathService::Get(base::DIR_START_MENU, &start_menu));
    shortcut_path_ =
        start_menu.Append(InstallUtil::GetShortcutName() + installer::kLnkExt);
  }

  void TearDown() override {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    EXPECT_FALSE(browser_util::internal::HasActivePinTaskRunnerForTesting());
    SetCanPinToTaskbarDelegate(nullptr);
  }

 protected:
  static bool BlockPinning() { return false; }

  static bool CreateShortcut(const base::FilePath& path,
                             const base::FilePath& target) {
    base::win::ShortcutProperties properties;
    properties.set_target(target);
    return base::win::CreateOrUpdateShortcutLink(
        path, properties, base::win::ShortcutOperation::kCreateAlways);
  }

  // The result the fallback should produce for `shortcut` once it reaches the
  // real `IPinnedList3`. That depends on the host: Windows 10 reports whether
  // it is pinned, but newer Windows 11 builds no longer provide the interface.
  static browser_util::PinResultMetric ExpectedIPinnedList3Result(
      const base::FilePath& shortcut,
      bool check_only) {
    const std::optional<bool> is_pinned = IsShortcutPinnedToTaskbar(shortcut);
    if (!is_pinned.has_value()) {
      return browser_util::PinResultMetric::kCOMError;
    }
    if (*is_pinned) {
      return browser_util::PinResultMetric::kAlreadyPinned;
    }
    // `BlockPinning()` makes the actual pin fail.
    return check_only ? browser_util::PinResultMetric::kSuccess
                      : browser_util::PinResultMetric::kTaskbarManagerError;
  }

  // `feature_list_` must be initialized before `task_environment_` starts
  // thread-pool workers.
  base::test::ScopedFeatureList feature_list_;
  base::test::ScopedOSInfoOverride os_override_{
      base::test::ScopedOSInfoOverride::Type::kWin10Pro21H1};
  base::ScopedPathOverride start_menu_override_{base::DIR_START_MENU};
  base::ScopedPathOverride common_start_menu_override_{
      base::DIR_COMMON_START_MENU};
  base::ScopedPathOverride user_desktop_override_{base::DIR_USER_DESKTOP};
  base::ScopedPathOverride common_desktop_override_{base::DIR_COMMON_DESKTOP};
  registry_util::RegistryOverrideManager registry_override_;
  base::win::ScopedCOMInitializer com_initializer_;
  content::BrowserTaskEnvironment task_environment_;
  std::wstring app_user_model_id_;
  base::FilePath exe_path_;
  base::FilePath shortcut_path_;
};

// Exercises the `IPinnedList3` fallback end to end when the Limited Access
// Feature is unavailable (`kWin10TaskbarPinFallback`).
class TaskbarManagerPinnedList3FallbackTest
    : public TaskbarManagerWin10PinnedList3TestBase {
 public:
  TaskbarManagerPinnedList3FallbackTest()
      : TaskbarManagerWin10PinnedList3TestBase(
            browser_util::kWin10TaskbarPinFallback) {}

  void SetUp() override {
    if (browser_util::PinLimitedAccessFeatureAvailable()) {
      GTEST_SKIP() << "The fallback only runs when the feature is unavailable.";
    }
    TaskbarManagerWin10PinnedList3TestBase::SetUp();
  }

 protected:
  // Runs `ShouldOfferToPin()` (if `check_only`) or `PinAppToTaskbar()` and
  // returns the single result it recorded.
  browser_util::PinResultMetric RunFlow(bool check_only,
                                        const std::wstring& app_user_model_id) {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<bool> future;
    if (check_only) {
      browser_util::ShouldOfferToPin(
          app_user_model_id,
          browser_util::PinAppToTaskbarChannel::kPinToTaskbarInfoBar,
          /*check_if_profiles_pinned=*/false, future.GetCallback());
    } else {
      browser_util::PinAppToTaskbar(
          app_user_model_id,
          browser_util::PinAppToTaskbarChannel::kSettingsPage,
          future.GetCallback());
    }
    const bool result = future.Get();
    const std::vector<base::Bucket> buckets = histogram_tester.GetAllSamples(
        check_only ? kShouldPinResultMetric : kPinResultMetric);
    EXPECT_EQ(1u, buckets.size());
    if (buckets.empty()) {
      return browser_util::PinResultMetric::kMaxValue;
    }
    const auto metric =
        static_cast<browser_util::PinResultMetric>(buckets[0].min);
    EXPECT_EQ(metric == browser_util::PinResultMetric::kSuccess, result);
    return metric;
  }
};

TEST_F(TaskbarManagerPinnedList3FallbackTest, NoShortcut) {
  EXPECT_EQ(browser_util::PinResultMetric::kPinningNotAllowed,
            RunFlow(/*check_only=*/true, app_user_model_id_));
  EXPECT_EQ(browser_util::PinResultMetric::kPinningNotAllowed,
            RunFlow(/*check_only=*/false, app_user_model_id_));
}

// A Start Menu shortcut for another install of the browser must not be pinned.
TEST_F(TaskbarManagerPinnedList3FallbackTest, ShortcutForOtherExeIgnored) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_,
                             exe_path_.DirName().Append(L"other_install.exe")));
  EXPECT_EQ(browser_util::PinResultMetric::kPinningNotAllowed,
            RunFlow(/*check_only=*/true, app_user_model_id_));
}

TEST_F(TaskbarManagerPinnedList3FallbackTest, PerUserShortcut) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  EXPECT_EQ(ExpectedIPinnedList3Result(shortcut_path_, /*check_only=*/true),
            RunFlow(/*check_only=*/true, app_user_model_id_));
  EXPECT_EQ(ExpectedIPinnedList3Result(shortcut_path_, /*check_only=*/false),
            RunFlow(/*check_only=*/false, app_user_model_id_));
}

TEST_F(TaskbarManagerPinnedList3FallbackTest, SystemLevelShortcut) {
  base::FilePath common_start_menu;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_COMMON_START_MENU, &common_start_menu));
  const base::FilePath shortcut = common_start_menu.Append(
      InstallUtil::GetShortcutName() + installer::kLnkExt);
  ASSERT_TRUE(CreateShortcut(shortcut, exe_path_));
  EXPECT_EQ(ExpectedIPinnedList3Result(shortcut, /*check_only=*/true),
            RunFlow(/*check_only=*/true, app_user_model_id_));
}

TEST_F(TaskbarManagerPinnedList3FallbackTest, DesktopShortcut) {
  base::FilePath user_desktop;
  ASSERT_TRUE(base::PathService::Get(base::DIR_USER_DESKTOP, &user_desktop));
  const base::FilePath shortcut =
      user_desktop.Append(InstallUtil::GetShortcutName() + installer::kLnkExt);
  ASSERT_TRUE(CreateShortcut(shortcut, exe_path_));
  EXPECT_EQ(ExpectedIPinnedList3Result(shortcut, /*check_only=*/true),
            RunFlow(/*check_only=*/true, app_user_model_id_));
}

// The "Do not allow pinning programs to the Taskbar" Group Policy wins, whether
// it is set per machine or per user.
TEST_F(TaskbarManagerPinnedList3FallbackTest, GroupPolicyBlocksFallback) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
    base::win::RegKey key(root,
                          L"Software\\Policies\\Microsoft\\Windows\\Explorer",
                          KEY_SET_VALUE);
    ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(L"NoPinningToTaskbar", 1));
    EXPECT_EQ(browser_util::PinResultMetric::kPinningNotAllowed,
              RunFlow(/*check_only=*/true, app_user_model_id_));
    EXPECT_EQ(browser_util::PinResultMetric::kPinningNotAllowed,
              RunFlow(/*check_only=*/false, app_user_model_id_));
    ASSERT_EQ(ERROR_SUCCESS, key.DeleteValue(L"NoPinningToTaskbar"));
  }
}

TEST_F(TaskbarManagerPinnedList3FallbackTest, NotUsedForOtherAppUserModelIds) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  EXPECT_EQ(browser_util::PinResultMetric::kFeatureNotAvailable,
            RunFlow(/*check_only=*/true, app_user_model_id_ + L".WebApp"));
}

TEST_F(TaskbarManagerPinnedList3FallbackTest, NotUsedOnUnsupportedWindows) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  // Windows 11, and Windows 10 before RS5 (kWin10Pro is version 1703).
  for (auto os : {base::test::ScopedOSInfoOverride::Type::kWin11Pro,
                  base::test::ScopedOSInfoOverride::Type::kWin10Pro}) {
    base::test::ScopedOSInfoOverride os_override(os);
    EXPECT_EQ(browser_util::PinResultMetric::kFeatureNotAvailable,
              RunFlow(/*check_only=*/true, app_user_model_id_));
  }
}

TEST_F(TaskbarManagerPinnedList3FallbackTest, NotUsedWhenFeatureDisabled) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(browser_util::kWin10TaskbarPinFallback);
  EXPECT_EQ(browser_util::PinResultMetric::kFeatureNotAvailable,
            RunFlow(/*check_only=*/true, app_user_model_id_));
}

// Exercises retrying via `IPinnedList3` when `ITaskbarManager` returns a
// retryable WinRT API error (`kWin10TaskbarPinFallbackOnError`), and verifies
// that it never activates or disturbs `kWin10TaskbarPinFallback` field trials.
class TaskbarManagerErrorFallbackTest
    : public TaskbarManagerWin10PinnedList3TestBase {
 public:
  TaskbarManagerErrorFallbackTest()
      : TaskbarManagerWin10PinnedList3TestBase(
            browser_util::kWin10TaskbarPinFallbackOnError) {}

 protected:
  browser_util::PinResultMetric RunErrorResult(
      bool check_only,
      const std::wstring& app_user_model_id,
      browser_util::PinResultMetric winrt_result) {
    base::test::TestFuture<browser_util::PinResultMetric> future;
    browser_util::internal::OnLimitedAccessFeatureResult(
        app_user_model_id, check_only, /*check_if_profiles_pinned=*/false,
        future.GetSequenceBoundCallback(), winrt_result);
    return future.Get();
  }

  // Installs separate inactive field trials for `kWin10TaskbarPinFallback` and
  // `kWin10TaskbarPinFallbackOnError` so tests can verify each path activates
  // only its own study.
  void InitIsolatedFallbackTrials(
      base::test::ScopedFeatureList& base_scope,
      base::test::ScopedFeatureList& override_scope) {
    base_scope.InitWithEmptyFeatureAndFieldTrialLists();

    scoped_refptr<base::FieldTrial> existing_trial =
        base::FieldTrialList::CreateFieldTrial("ExistingFallbackStudy",
                                               "Enabled");
    scoped_refptr<base::FieldTrial> error_trial =
        base::FieldTrialList::CreateFieldTrial("ErrorFallbackStudy", "Enabled");
    ASSERT_TRUE(existing_trial);
    ASSERT_TRUE(error_trial);
    ASSERT_FALSE(base::FieldTrialList::IsTrialActive("ExistingFallbackStudy"));
    ASSERT_FALSE(base::FieldTrialList::IsTrialActive("ErrorFallbackStudy"));

    auto custom_feature_list = std::make_unique<base::FeatureList>();
    custom_feature_list->RegisterFieldTrialOverride(
        browser_util::kWin10TaskbarPinFallback.name,
        base::FeatureList::OVERRIDE_ENABLE_FEATURE, existing_trial.get());
    custom_feature_list->RegisterFieldTrialOverride(
        browser_util::kWin10TaskbarPinFallbackOnError.name,
        base::FeatureList::OVERRIDE_ENABLE_FEATURE, error_trial.get());

    override_scope.InitWithFeatureList(std::move(custom_feature_list));
  }
};

TEST_F(TaskbarManagerErrorFallbackTest, RetriesOnRetryableWinRTErrors) {
  // Without a matching shortcut, `PinWithPinnedList3()` always returns
  // `kPinningNotAllowed`, proving even `kCOMError` enters the fallback on
  // Windows 11 hosts where `IsShortcutPinnedToTaskbar()` returns nullopt.
  EXPECT_EQ(browser_util::PinResultMetric::kPinningNotAllowed,
            RunErrorResult(/*check_only=*/true, app_user_model_id_,
                           browser_util::PinResultMetric::kCOMError));

  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  for (auto error : {browser_util::PinResultMetric::kCOMError,
                     browser_util::PinResultMetric::kTaskbarManagerError}) {
    EXPECT_EQ(ExpectedIPinnedList3Result(shortcut_path_, /*check_only=*/true),
              RunErrorResult(/*check_only=*/true, app_user_model_id_, error));
    EXPECT_EQ(ExpectedIPinnedList3Result(shortcut_path_, /*check_only=*/false),
              RunErrorResult(/*check_only=*/false, app_user_model_id_, error));
  }
}

// Policy blocks, user-dismissed confirmation dialogs (`kPinCurrentAppFailed`),
// async result failures (`kPostAsyncResultsFailed`, which may occur after the
// confirmation dialog was shown), already-pinned states, and successes must
// never be retried via `IPinnedList3`.
TEST_F(TaskbarManagerErrorFallbackTest, DoesNotRetryNonRetryableResults) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  for (auto result : {browser_util::PinResultMetric::kSuccess,
                      browser_util::PinResultMetric::kPostAsyncResultsFailed,
                      browser_util::PinResultMetric::kPinningNotAllowed,
                      browser_util::PinResultMetric::kAlreadyPinned,
                      browser_util::PinResultMetric::kPinCurrentAppFailed}) {
    EXPECT_EQ(result,
              RunErrorResult(/*check_only=*/false, app_user_model_id_, result));
  }
}

TEST_F(TaskbarManagerErrorFallbackTest, GroupPolicyBlocksErrorFallback) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
    base::win::RegKey key(root,
                          L"Software\\Policies\\Microsoft\\Windows\\Explorer",
                          KEY_SET_VALUE);
    ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(L"NoPinningToTaskbar", 1));
    EXPECT_EQ(browser_util::PinResultMetric::kPinningNotAllowed,
              RunErrorResult(/*check_only=*/true, app_user_model_id_,
                             browser_util::PinResultMetric::kCOMError));
    ASSERT_EQ(ERROR_SUCCESS, key.DeleteValue(L"NoPinningToTaskbar"));
  }
}

TEST_F(TaskbarManagerErrorFallbackTest,
       NotUsedWhenFeatureDisabledEvenIfExistingFallbackEnabled) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{browser_util::kWin10TaskbarPinFallback},
      /*disabled_features=*/{browser_util::kWin10TaskbarPinFallbackOnError});
  EXPECT_EQ(browser_util::PinResultMetric::kCOMError,
            RunErrorResult(/*check_only=*/true, app_user_model_id_,
                           browser_util::PinResultMetric::kCOMError));
}

TEST_F(TaskbarManagerErrorFallbackTest, NotUsedOnUnsupportedWindowsOrWebApp) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));
  EXPECT_EQ(browser_util::PinResultMetric::kCOMError,
            RunErrorResult(/*check_only=*/true, app_user_model_id_ + L".WebApp",
                           browser_util::PinResultMetric::kCOMError));

  // Windows 11, and Windows 10 before RS5 (kWin10Pro is version 1703).
  for (auto os : {base::test::ScopedOSInfoOverride::Type::kWin11Pro,
                  base::test::ScopedOSInfoOverride::Type::kWin10Pro}) {
    base::test::ScopedOSInfoOverride os_override(os);
    EXPECT_EQ(browser_util::PinResultMetric::kCOMError,
              RunErrorResult(/*check_only=*/true, app_user_model_id_,
                             browser_util::PinResultMetric::kCOMError));
  }
}

// Verifies complete experiment isolation: handling a WinRT error activates only
// `kWin10TaskbarPinFallbackOnError`'s trial (and only on retryable errors),
// never activating a trial attached to the running `kWin10TaskbarPinFallback`
// study.
TEST_F(TaskbarManagerErrorFallbackTest, DoesNotActivateExistingFallbackTrial) {
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));

  base::test::ScopedFeatureList base_scope;
  base::test::ScopedFeatureList override_scope;
  ASSERT_NO_FATAL_FAILURE(
      InitIsolatedFallbackTrials(base_scope, override_scope));

  // Non-retryable results must not activate either trial.
  EXPECT_EQ(browser_util::PinResultMetric::kPinningNotAllowed,
            RunErrorResult(/*check_only=*/true, app_user_model_id_,
                           browser_util::PinResultMetric::kPinningNotAllowed));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("ExistingFallbackStudy"));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("ErrorFallbackStudy"));

  // Unsupported OS versions (Windows 11) must not activate either trial even on
  // a retryable WinRT error.
  {
    base::test::ScopedOSInfoOverride win11_override(
        base::test::ScopedOSInfoOverride::Type::kWin11Pro);
    EXPECT_EQ(browser_util::PinResultMetric::kCOMError,
              RunErrorResult(/*check_only=*/true, app_user_model_id_,
                             browser_util::PinResultMetric::kCOMError));
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive("ExistingFallbackStudy"));
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive("ErrorFallbackStudy"));
  }

  // A retryable WinRT error activates only the error-fallback trial.
  EXPECT_EQ(ExpectedIPinnedList3Result(shortcut_path_, /*check_only=*/true),
            RunErrorResult(/*check_only=*/true, app_user_model_id_,
                           browser_util::PinResultMetric::kCOMError));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("ExistingFallbackStudy"));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive("ErrorFallbackStudy"));
}

// Reverse isolation check: the existing `!PinLimitedAccessFeatureAvailable()`
// fallback path activates only `kWin10TaskbarPinFallback`'s trial and never
// touches `kWin10TaskbarPinFallbackOnError`.
TEST_F(TaskbarManagerErrorFallbackTest,
       ExistingFallbackDoesNotActivateErrorFallbackTrial) {
  if (browser_util::PinLimitedAccessFeatureAvailable()) {
    GTEST_SKIP() << "The existing fallback only runs when LAF is unavailable.";
  }
  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));

  base::test::ScopedFeatureList base_scope;
  base::test::ScopedFeatureList override_scope;
  ASSERT_NO_FATAL_FAILURE(
      InitIsolatedFallbackTrials(base_scope, override_scope));

  base::test::TestFuture<bool> future;
  browser_util::ShouldOfferToPin(
      app_user_model_id_,
      browser_util::PinAppToTaskbarChannel::kPinToTaskbarInfoBar,
      /*check_if_profiles_pinned=*/false, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_TRUE(base::FieldTrialList::IsTrialActive("ExistingFallbackStudy"));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("ErrorFallbackStudy"));
}

TEST_F(TaskbarManagerErrorFallbackTest, RecordsFallbackOnErrorHistogram) {
  static constexpr char kShouldPinFallbackHistogram[] =
      "Windows.ShouldPinToTaskbarFallbackOnErrorResult";
  static constexpr char kPinFallbackHistogram[] =
      "Windows.TaskbarPinFallbackOnErrorResult";

  ASSERT_TRUE(CreateShortcut(shortcut_path_, exe_path_));

  {
    base::HistogramTester histogram_tester;
    const auto expected =
        ExpectedIPinnedList3Result(shortcut_path_, /*check_only=*/true);
    EXPECT_EQ(expected,
              RunErrorResult(/*check_only=*/true, app_user_model_id_,
                             browser_util::PinResultMetric::kCOMError));
    histogram_tester.ExpectUniqueSample(kShouldPinFallbackHistogram, expected,
                                        1);
    histogram_tester.ExpectTotalCount(kPinFallbackHistogram, 0);
  }

  {
    base::HistogramTester histogram_tester;
    const auto expected =
        ExpectedIPinnedList3Result(shortcut_path_, /*check_only=*/false);
    EXPECT_EQ(expected,
              RunErrorResult(/*check_only=*/false, app_user_model_id_,
                             browser_util::PinResultMetric::kCOMError));
    histogram_tester.ExpectTotalCount(kShouldPinFallbackHistogram, 0);
    histogram_tester.ExpectUniqueSample(kPinFallbackHistogram, expected, 1);
  }

  // Non-retryable errors and disabled-feature runs must not emit the histogram.
  {
    base::HistogramTester histogram_tester;
    EXPECT_EQ(
        browser_util::PinResultMetric::kPinningNotAllowed,
        RunErrorResult(/*check_only=*/true, app_user_model_id_,
                       browser_util::PinResultMetric::kPinningNotAllowed));
    base::test::ScopedFeatureList disabled_feature;
    disabled_feature.InitAndDisableFeature(
        browser_util::kWin10TaskbarPinFallbackOnError);
    EXPECT_EQ(browser_util::PinResultMetric::kCOMError,
              RunErrorResult(/*check_only=*/true, app_user_model_id_,
                             browser_util::PinResultMetric::kCOMError));
    histogram_tester.ExpectTotalCount(kShouldPinFallbackHistogram, 0);
    histogram_tester.ExpectTotalCount(kPinFallbackHistogram, 0);
  }
}
