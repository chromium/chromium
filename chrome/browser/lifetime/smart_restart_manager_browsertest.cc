// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/smart_restart_manager.h"

#include <optional>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/default_clock.h"
#include "base/time/default_tick_clock.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/lifetime/restartability_monitor.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/profiles/profile_ui_test_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/upgrade_detector/upgrade_detector.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/site_engagement/content/site_engagement_score.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/events/keycodes/dom/dom_code.h"

namespace smart_restart {

namespace {

using Blocker = ExtendedRestartabilityState::SmartRestartBlocker;

class PageNodeInteractionWaiter : public performance_manager::PageNodeObserver {
 public:
  explicit PageNodeInteractionWaiter(content::WebContents* contents)
      : target_contents_(contents) {
    observation_.Observe(performance_manager::PerformanceManager::GetGraph());
  }

  void Wait() {
    auto page_node = performance_manager::PerformanceManager::
        GetPrimaryPageNodeForWebContents(target_contents_);
    if (page_node && page_node->HadFormInteraction()) {
      return;
    }
    run_loop_.Run();
  }

  void OnHadFormInteractionChanged(
      const performance_manager::PageNode* page_node) override {
    if (page_node->GetWebContents().get() == target_contents_ &&
        page_node->HadFormInteraction() && run_loop_.running()) {
      run_loop_.Quit();
    }
  }

 private:
  const raw_ptr<content::WebContents> target_contents_;
  base::RunLoop run_loop_;
  base::ScopedObservation<performance_manager::Graph,
                          performance_manager::PageNodeObserver>
      observation_{this};
};

class FakeUpgradeDetector : public UpgradeDetector {
 public:
  FakeUpgradeDetector()
      : UpgradeDetector(base::DefaultClock::GetInstance(),
                        base::DefaultTickClock::GetInstance()) {}

  base::Time GetAnnoyanceLevelDeadline(
      UpgradeNotificationAnnoyanceLevel level) override {
    return base::Time();
  }

  void SetUpgradeAvailable() {
    set_upgrade_available(UPGRADE_AVAILABLE_REGULAR);
    NotifyUpgrade();
  }
};

#if !BUILDFLAG(IS_CHROMEOS)
void FireTimer(base::OneShotTimer& timer) {
  CHECK(timer.IsRunning());
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&base::OneShotTimer::FireNow, base::Unretained(&timer))
          .Then(run_loop.QuitClosure()));
  run_loop.Run();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace

class SmartRestartManagerTestBase : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    // Explicitly set the default to unmanaged.
    platform_management_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForPlatform(),
            policy::EnterpriseManagementAuthority::NONE);

    // Inject our fake detector into the manager.
    manager_ = std::make_unique<SmartRestartManager>(&fake_upgrade_detector_);
  }

  void TearDownOnMainThread() override {
    manager_.reset();
    platform_management_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  base::test::ScopedFeatureList feature_list_;
  FakeUpgradeDetector fake_upgrade_detector_;
  std::unique_ptr<SmartRestartManager> manager_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      platform_management_;
};

class SmartRestartManagerBrowserTest : public SmartRestartManagerTestBase {
 public:
  SmartRestartManagerBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kSmartRestart, features::kSmartRestartLockScreen}, {});
  }
};

class SmartRestartManagerPolicyBrowserTest : public policy::PolicyTest {
 public:
  SmartRestartManagerPolicyBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kSmartRestart, features::kSmartRestartLockScreen}, {});
  }

 protected:
  void SetUpOnMainThread() override {
    policy::PolicyTest::SetUpOnMainThread();

    // Inject our fake detector into the manager.
    manager_ = std::make_unique<SmartRestartManager>(&fake_upgrade_detector_);
  }

  void TearDownOnMainThread() override {
    manager_.reset();
    policy::PolicyTest::TearDownOnMainThread();
  }

  void SetRelaunchWindowPolicy(int start_hour,
                               int start_minute,
                               int duration_mins) {
    base::DictValue entry;
    entry.SetByDottedPath("start.hour", start_hour);
    entry.SetByDottedPath("start.minute", start_minute);
    entry.Set("duration_mins", duration_mins);
    base::ListValue entries;
    entries.Append(std::move(entry));
    base::DictValue dict;
    dict.Set("entries", std::move(entries));

    policy::PolicyMap policies;
    policies.Set(policy::key::kRelaunchWindow, policy::POLICY_LEVEL_MANDATORY,
                 policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
                 base::Value(std::move(dict)), nullptr);
    UpdateProviderPolicy(policies);
  }

  base::test::ScopedFeatureList feature_list_;
  FakeUpgradeDetector fake_upgrade_detector_;
  std::unique_ptr<SmartRestartManager> manager_;
};

#if BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(SmartRestartManagerBrowserTest,
                       TriggersRestartOnZeroWindow) {
  base::HistogramTester histogram_tester;
  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Close all windows.
  // We use a preference check because we can't easily intercept the exit(0)
  // call in a browser test without ending the test prematurely.
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));

  CloseBrowserSynchronously(browser());

  ASSERT_TRUE(manager_->zero_window_timer_for_testing().IsRunning());
  EXPECT_EQ(manager_->zero_window_timer_for_testing().GetCurrentDelay(),
            features::kSmartRestartDelay.Get());
  FireTimer(manager_->zero_window_timer_for_testing());

  EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
  EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            chrome::RestartReason::kZeroWindow);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.ZeroWindow.ExecutionOutcome",
      ExecutionOutcome::kExecuted, 1);

  histogram_tester.ExpectTotalCount(
      "Session.SmartRestart.ZeroWindow.TimeSinceUpgradeDetected", 1);

  // Cleanup to prevent actual restart during teardown.
  browser_shutdown::SetTryingToQuit(false);
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            std::nullopt);
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerBrowserTest,
                       AllowsRestartOnZeroWindowWhenManagedByDefault) {
  base::HistogramTester histogram_tester;
  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // Mark device as managed.
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::CLOUD);

  // 2. Action: Close all windows.
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));

  CloseBrowserSynchronously(browser());

  ASSERT_TRUE(manager_->zero_window_timer_for_testing().IsRunning());
  FireTimer(manager_->zero_window_timer_for_testing());

  EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
  EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            chrome::RestartReason::kZeroWindow);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.ZeroWindow.ExecutionOutcome",
      ExecutionOutcome::kExecuted, 1);

  histogram_tester.ExpectTotalCount(
      "Session.SmartRestart.ZeroWindow.TimeSinceUpgradeDetected", 1);

  // Cleanup to prevent actual restart during teardown.
  browser_shutdown::SetTryingToQuit(false);
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            std::nullopt);
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerBrowserTest,
                       CancelsRestartOnWindowOpen) {
  base::HistogramTester histogram_tester;
  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Close all windows to start the timer.
  Profile* profile = browser()->GetProfile();
  PrefService* local_state = g_browser_process->local_state();

  // Keep the process and profile alive between windows.
  ScopedKeepAlive keep_alive(KeepAliveOrigin::BROWSER,
                             KeepAliveRestartOption::DISABLED);
  ScopedProfileKeepAlive profile_keep_alive(
      profile, ProfileKeepAliveOrigin::kBrowserWindow);

  CloseBrowserSynchronously(browser());
  ASSERT_TRUE(manager_->zero_window_timer_for_testing().IsRunning());

  CreateBrowser(profile);
  EXPECT_GT(GlobalBrowserCollection::GetInstance()->GetSize(), 0u);
  EXPECT_FALSE(manager_->zero_window_timer_for_testing().IsRunning());

  // The restart should NOT have been triggered.
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.ZeroWindow.ExecutionOutcome",
      ExecutionOutcome::kCancelledByUser, 1);

  histogram_tester.ExpectTotalCount(
      "Session.SmartRestart.ZeroWindow.RemainingTimeAtCancellation", 1);
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerBrowserTest,
                       BlockWhenProfilePickerOpen) {
  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Open the Profile Picker.
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kOnStartup));
  profiles::testing::WaitForPickerWidgetCreated();
  EXPECT_TRUE(ProfilePicker::IsOpen());

  // 3. Action: Close all browser windows.
  PrefService* local_state = g_browser_process->local_state();
  CloseBrowserSynchronously(browser());

  EXPECT_FALSE(manager_->zero_window_timer_for_testing().IsRunning());

  // The restart should NOT have been triggered because the Profile Picker is
  // open.
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerBrowserTest,
                       HandlesOverlappingTimers_LockThenZeroWindow) {
  base::HistogramTester histogram_tester;

  // 1. Keep the browser process alive even when all windows close.
  ScopedKeepAlive keep_alive(KeepAliveOrigin::BROWSER,
                             KeepAliveRestartOption::DISABLED);
  ScopedProfileKeepAlive profile_keep_alive(
      browser()->GetProfile(), ProfileKeepAliveOrigin::kBrowserWindow);

  // 2. Setup: 1 window open and a pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action 1: Simulate Lock. (Starts Lock Screen timer).
  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());

  // 3. Action 2: Close the last window. (Starts Zero Window timer).
  CloseBrowserSynchronously(browser());
  ASSERT_TRUE(manager_->zero_window_timer_for_testing().IsRunning());

  FireTimer(manager_->lock_screen_timer_for_testing());
  EXPECT_FALSE(manager_->zero_window_timer_for_testing().IsRunning());

  // 5. Verify that only ONE restart was executed.
  int zero_window_executions = histogram_tester.GetBucketCount(
      "Session.SmartRestart.ZeroWindow.ExecutionOutcome",
      static_cast<int>(ExecutionOutcome::kExecuted));

  int lock_screen_executions = histogram_tester.GetBucketCount(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kExecuted));

  EXPECT_EQ(1, zero_window_executions + lock_screen_executions);

  // Cleanup to prevent actual restart during teardown.
  PrefService* local_state = g_browser_process->local_state();
  browser_shutdown::SetTryingToQuit(false);
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, false);
  local_state->SetBoolean(prefs::kRestartInBackgroundOnShutdown, false);
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerPolicyBrowserTest,
                       BlocksRestartOnZeroWindowByEnterprisePolicyDisabled) {
  base::HistogramTester histogram_tester;
  policy::PolicyMap policies;
  policies.Set(policy::key::kUpdateOnZeroWindowEnabled,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(false), nullptr);
  UpdateProviderPolicy(policies);

  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Close all windows.
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));

  CloseBrowserSynchronously(browser());

  // 3. Verification: Manager should not start zero-window timer or set prefs.
  EXPECT_FALSE(manager_->zero_window_timer_for_testing().IsRunning());

  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));

  histogram_tester.ExpectTotalCount(
      "Session.SmartRestart.ZeroWindow.ExecutionOutcome", 0);

  // Cleanup to prevent actual restart during teardown.
  browser_shutdown::SetTryingToQuit(false);
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerPolicyBrowserTest,
                       AllowsRestartOnZeroWindowByEnterprisePolicyEnabled) {
  base::HistogramTester histogram_tester;

  // Explicitly mark device as managed to trigger default block.
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::CLOUD);

  // Enable policy explicitly.
  policy::PolicyMap policies;
  policies.Set(policy::key::kUpdateOnZeroWindowEnabled,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(true), nullptr);
  UpdateProviderPolicy(policies);

  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Close all windows.
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));

  CloseBrowserSynchronously(browser());

  ASSERT_TRUE(manager_->zero_window_timer_for_testing().IsRunning());
  FireTimer(manager_->zero_window_timer_for_testing());

  EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
  EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.ZeroWindow.ExecutionOutcome",
      ExecutionOutcome::kExecuted, 1);

  // Cleanup to prevent actual restart during teardown.
  browser_shutdown::SetTryingToQuit(false);
  local_state->SetBoolean(prefs::kRestartLastSessionOnShutdown, false);
}
#endif  // BUILDFLAG(IS_MAC)

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SmartRestartManagerBrowserTest,
                       TriggersRestartOnLockScreen) {
  base::HistogramTester histogram_tester;
  Profile* profile = browser()->GetProfile();

  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Simulate Lock.
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));

  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());
  EXPECT_EQ(manager_->lock_screen_timer_for_testing().GetCurrentDelay(),
            features::kSmartRestartLockScreenDelay.Get());
  FireTimer(manager_->lock_screen_timer_for_testing());

  EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            chrome::RestartReason::kLockScreen);
  EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

  ASSERT_TRUE(profile);
  const auto& dict =
      profile->GetPrefs()->GetDict(prefs::kPreSmartRestartSessionState);
  EXPECT_EQ(dict.FindInt(SessionRestore::kNormalTabsKey).value_or(0), 1);
  EXPECT_EQ(dict.FindInt(SessionRestore::kNormalWindowsKey).value_or(0), 1);
  EXPECT_FALSE(dict.FindInt(SessionRestore::kAppTabsKey).has_value());
  EXPECT_FALSE(dict.FindInt(SessionRestore::kAppWindowsKey).has_value());

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kExecuted), 1);

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome.LowTab",
      static_cast<int>(ExtendedExecutionOutcome::kExecuted), 1);

  histogram_tester.ExpectTotalCount(
      "Session.SmartRestart.Lock.TimeSinceUpgradeDetected", 1);

  // Cleanup.
  browser_shutdown::SetTryingToQuit(false);
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            std::nullopt);
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerBrowserTest,
                       AllowsRestartOnLockScreenWhenManagedByDefault) {
  base::HistogramTester histogram_tester;
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::CLOUD);

  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Simulate Lock.
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));

  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());
  FireTimer(manager_->lock_screen_timer_for_testing());

  EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kExecuted), 1);

  // Cleanup.
  browser_shutdown::SetTryingToQuit(false);
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            std::nullopt);
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerPolicyBrowserTest,
                       BlocksRestartOnLockScreenOutsideRelaunchWindow) {
  base::HistogramTester histogram_tester;

  // Set a 1-minute relaunch window 12 hours away from current local time.
  base::Time::Exploded now_exploded;
  base::Time::Now().LocalExplode(&now_exploded);
  int outside_hour = (now_exploded.hour + 12) % 24;
  SetRelaunchWindowPolicy(outside_hour, /*start_minute=*/0,
                          /*duration_mins=*/1);

  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Simulate Lock.
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));

  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());
  FireTimer(manager_->lock_screen_timer_for_testing());

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kBlockedByPolicy), 1);

  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerPolicyBrowserTest,
                       AllowsRestartOnLockScreenWithinRelaunchWindow) {
  base::HistogramTester histogram_tester;

  // Set a 24-hour (1440-minute) relaunch window so current time is guaranteed
  // to be within the window.
  SetRelaunchWindowPolicy(/*start_hour=*/0, /*start_minute=*/0,
                          /*duration_mins=*/1440);

  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Simulate Lock.
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));

  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());
  FireTimer(manager_->lock_screen_timer_for_testing());

  EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kExecuted), 1);

  // Cleanup.
  browser_shutdown::SetTryingToQuit(false);
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            std::nullopt);
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartInBackgroundOnShutdown));
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerBrowserTest,
                       BlockOnLockScreenHighDisruption) {
  base::HistogramTester histogram_tester;
  // 1. Setup: Pending update and a "High Disruption" blocker (e.g. Incognito).
  fake_upgrade_detector_.SetUpgradeAvailable();
  CreateIncognitoBrowser(browser()->GetProfile());

  // 2. Action: Simulate Lock.
  PrefService* local_state = g_browser_process->local_state();
  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());
  FireTimer(manager_->lock_screen_timer_for_testing());

  // The restart should NOT have been triggered.
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
            std::nullopt);

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kBlockedByDisruptionLevel), 1);

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome.LowTab",
      static_cast<int>(ExtendedExecutionOutcome::kBlockedByDisruptionLevel), 1);
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerBrowserTest, CancelsRestartOnUnlock) {
  base::HistogramTester histogram_tester;

  // 1. Setup: Pending update.
  fake_upgrade_detector_.SetUpgradeAvailable();

  // 2. Action: Simulate Lock.
  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());

  // 3. Action: Simulate Unlock.
  manager_->SetLockedStateForTesting(false);
  EXPECT_FALSE(manager_->lock_screen_timer_for_testing().IsRunning());

  // 4. Verification: Telemetry.
  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kCancelledByUser), 1);

  // Verify that the remaining time was logged!
  histogram_tester.ExpectTotalCount(
      "Session.SmartRestart.Lock.RemainingTimeAtCancellation", 1);
}

class SmartRestartManagerConservativeBrowserTest
    : public SmartRestartManagerTestBase {
 public:
  SmartRestartManagerConservativeBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kSmartRestartLockScreen,
          {{"lock_disruption_threshold", "0"}}}},
        {});
  }
};

IN_PROC_BROWSER_TEST_F(SmartRestartManagerConservativeBrowserTest,
                       BlockOnLockScreen_TabBlockers) {
  base::HistogramTester histogram_tester;

  // 1. Setup Tab 1: Pinned.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
  browser()->tab_strip_model()->SetTabPinned(0, true);

  // 2. Setup Tab 2: PDF Mime Type.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("data:application/pdf,test"),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  fake_upgrade_detector_.SetUpgradeAvailable();
  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());
  FireTimer(manager_->lock_screen_timer_for_testing());

  // 4. Verify metrics.
  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kBlockedByDisruptionLevel), 1);

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome.LowTab",
      static_cast<int>(ExtendedExecutionOutcome::kBlockedByDisruptionLevel), 1);

  histogram_tester.ExpectBucketCount(
      "Session.SmartRestart.Lock.ProtectionReason",
      static_cast<int>(Blocker::kPinnedTab), 1);

  histogram_tester.ExpectBucketCount(
      "Session.SmartRestart.Lock.ProtectionReason.LowTab",
      static_cast<int>(Blocker::kPinnedTab), 1);

  histogram_tester.ExpectBucketCount(
      "Session.SmartRestart.Lock.ProtectionReason",
      static_cast<int>(Blocker::kPdf), 1);

  histogram_tester.ExpectBucketCount(
      "Session.SmartRestart.Lock.ProtectionReason.LowTab",
      static_cast<int>(Blocker::kPdf), 1);
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerConservativeBrowserTest,
                       BlockOnLockScreen_PageNodeBlockers) {
  base::HistogramTester histogram_tester;

  // 1. Setup session: Navigate to a page with an input field.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      GURL("data:text/html,<html><body><input id='t'></body></html>")));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  PageNodeInteractionWaiter waiter(web_contents);

  // 2. Simulate form interaction.
  ASSERT_TRUE(
      content::ExecJs(web_contents, "document.getElementById('t').focus();"));
  content::SimulateKeyPress(web_contents, ui::DomKey::FromCharacter('a'),
                            ui::DomCode::US_A, ui::VKEY_A, false, false, false,
                            false);

  waiter.Wait();

  // 3. Simulate Lock.
  fake_upgrade_detector_.SetUpgradeAvailable();
  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());
  FireTimer(manager_->lock_screen_timer_for_testing());

  // 4. Verify metrics.
  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kBlockedByDisruptionLevel), 1);

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome.LowTab",
      static_cast<int>(ExtendedExecutionOutcome::kBlockedByDisruptionLevel), 1);

  histogram_tester.ExpectBucketCount(
      "Session.SmartRestart.Lock.ProtectionReason",
      static_cast<int>(Blocker::kFormInteractions), 1);

  histogram_tester.ExpectBucketCount(
      "Session.SmartRestart.Lock.ProtectionReason.LowTab",
      static_cast<int>(Blocker::kFormInteractions), 1);
}

IN_PROC_BROWSER_TEST_F(SmartRestartManagerConservativeBrowserTest,
                       BlockOnLockScreen_OpportunityMetrics) {
  base::HistogramTester histogram_tester;

  // 1. Setup session: 1 tab, simulate video capture (High Disruption).
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("data:text/html,<html><body>Capturing</body></html>")));
  performance_manager::PageLiveStateDecorator::OnIsCapturingVideoChanged(
      browser()->tab_strip_model()->GetActiveWebContents(), true);

  // 2. Simulate Lock.
  fake_upgrade_detector_.SetUpgradeAvailable();
  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());
  FireTimer(manager_->lock_screen_timer_for_testing());

  // 3. Verify metrics.
  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome",
      static_cast<int>(ExtendedExecutionOutcome::kBlockedByDisruptionLevel), 1);

  histogram_tester.ExpectUniqueSample(
      "Session.SmartRestart.Lock.ExecutionOutcome.LowTab",
      static_cast<int>(ExtendedExecutionOutcome::kBlockedByDisruptionLevel), 1);

  // Verify specific blocker is present.
  histogram_tester.ExpectBucketCount(
      "Session.SmartRestart.Lock.ProtectionReason",
      static_cast<int>(Blocker::kCapturingVideo), 1);

  histogram_tester.ExpectBucketCount(
      "Session.SmartRestart.Lock.ProtectionReason.LowTab",
      static_cast<int>(Blocker::kCapturingVideo), 1);
}

class SmartRestartManagerBypassBeforeUnloadParameterizedTest
    : public SmartRestartManagerTestBase,
      public ::testing::WithParamInterface<double> {
 public:
  SmartRestartManagerBypassBeforeUnloadParameterizedTest() {
    double threshold = GetParam();
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kSmartRestart, {}},
         {features::kSmartRestartLockScreen,
          {{"lock_bypass_beforeunload_threshold",
            base::NumberToString(threshold)}}}},
        {});
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    SmartRestartManagerBypassBeforeUnloadParameterizedTest,
    ::testing::Values(-1.0,
                      15.0,
                      site_engagement::SiteEngagementScore::kMaxPoints + 1.0));

IN_PROC_BROWSER_TEST_P(SmartRestartManagerBypassBeforeUnloadParameterizedTest,
                       LockScreenRestartWithBeforeUnload) {
  base::HistogramTester histogram_tester;
  PrefService* local_state = g_browser_process->local_state();

  // Navigate to a page and add a beforeunload handler + user activation.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::ExecJs(tab, "window.onbeforeunload = () => 'draft';"));
  content::PrepContentsForBeforeUnloadTest(tab);

  // Setup: Pending update and lock screen.
  fake_upgrade_detector_.SetUpgradeAvailable();
  EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));

  manager_->SetLockedStateForTesting(true);
  ASSERT_TRUE(manager_->lock_screen_timer_for_testing().IsRunning());
  FireTimer(manager_->lock_screen_timer_for_testing());

  double threshold = GetParam();
  if (threshold < 0.0) {
    // Range 1 (Disabled): The restart is blocked, and beforeunload keeps High
    // Disruption.
    EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
    EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
              std::nullopt);

    histogram_tester.ExpectUniqueSample(
        "Session.SmartRestart.Lock.ExecutionOutcome",
        static_cast<int>(ExtendedExecutionOutcome::kBlockedByDisruptionLevel),
        1);

    histogram_tester.ExpectBucketCount(
        "Session.SmartRestart.Lock.ProtectionReason",
        static_cast<int>(Blocker::kBeforeUnloadHandler), 1);

    // Cleanup to prevent beforeunload prompt from blocking test teardown.
    ASSERT_TRUE(content::ExecJs(tab, "window.onbeforeunload = null;"));
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  } else if (threshold <= site_engagement::SiteEngagementScore::kMaxPoints) {
    // Range 2 (Live Gate): The restart executes successfully, invoking
    // RelaunchIgnoreUnloadHandlers. In our test case the tab's score is 0.0
    // which is <= threshold (15.0).
    EXPECT_TRUE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
              chrome::RestartReason::kLockScreen);
    EXPECT_FALSE(local_state->HasPrefPath(prefs::kPendingRestartReason));
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

    histogram_tester.ExpectUniqueSample(
        "Session.SmartRestart.Lock.ExecutionOutcome",
        static_cast<int>(ExtendedExecutionOutcome::kExecuted), 1);

    histogram_tester.ExpectUniqueSample(
        "Session.SmartRestart.Lock.SuppressedBeforeUnloadRatio", 100, 1);

    histogram_tester.ExpectUniqueSample(
        "Session.SmartRestart.Lock.SuppressedBeforeUnloadCount", 1, 1);

    histogram_tester.ExpectUniqueSample(
        "Session.SmartRestart.Lock.SuppressedBeforeUnloadEngagementScore", 0,
        1);

    // Cleanup to prevent actual restart during teardown.
    browser_shutdown::SetTryingToQuit(false);
    EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
              std::nullopt);
    EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
  } else {
    // Range 3 (Dry-Run): The relaunch is intercepted, metrics are logged, and
    // returns without relaunching.
    EXPECT_FALSE(local_state->GetBoolean(prefs::kRestartLastSessionOnShutdown));
    EXPECT_EQ(browser_shutdown::GetPendingRestartReasonForTesting(),
              std::nullopt);

    histogram_tester.ExpectUniqueSample(
        "Session.SmartRestart.Lock.ExecutionOutcome",
        static_cast<int>(ExtendedExecutionOutcome::kExecuted), 1);

    histogram_tester.ExpectUniqueSample(
        "Session.SmartRestart.Lock.SuppressedBeforeUnloadRatio", 100, 1);

    histogram_tester.ExpectUniqueSample(
        "Session.SmartRestart.Lock.SuppressedBeforeUnloadCount", 1, 1);

    histogram_tester.ExpectUniqueSample(
        "Session.SmartRestart.Lock.SuppressedBeforeUnloadEngagementScore", 0,
        1);

    // Cleanup to prevent beforeunload prompt from blocking test teardown.
    ASSERT_TRUE(content::ExecJs(tab, "window.onbeforeunload = null;"));
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  }
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace smart_restart
