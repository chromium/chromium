// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/restart_classifier.h"

#include <array>

#include "base/time/time.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_lifetime {
namespace {

constexpr char kOldVersion[] = "140.0.0.0";
constexpr char kCurrentVersion[] = "141.0.0.0";

base::Time FixedShutdownTime() {
  return base::Time::FromSecondsSinceUnixEpoch(1760000000);
}

browser_shutdown::ShutdownSnapshot MakeCleanQuitSnapshot() {
  browser_shutdown::ShutdownSnapshot snapshot;
  snapshot.previous_version = kCurrentVersion;
  snapshot.clean_quit = true;
  return snapshot;
}

browser_shutdown::ShutdownSnapshot MakeUpgradeSnapshot() {
  browser_shutdown::ShutdownSnapshot snapshot;
  snapshot.previous_version = kOldVersion;
  snapshot.clean_quit = false;
  return snapshot;
}

browser_shutdown::ShutdownSnapshot MakeOsShutdownSnapshot(
    base::Time timestamp) {
  browser_shutdown::ShutdownSnapshot snapshot;
  snapshot.previous_version = kCurrentVersion;
  snapshot.clean_quit = false;
  snapshot.is_os_shutdown = true;
  snapshot.os_shutdown_timestamp = timestamp;
  return snapshot;
}

ClassifierInputs MakeBaseInputs() {
  ClassifierInputs inputs;
  inputs.was_last_shutdown_clean = true;
  inputs.current_version = kCurrentVersion;
  return inputs;
}

TEST(RestartClassifierTest, VersionComparisonForUpdateRestarts) {
  struct Case {
    const char* previous_version;
    const char* current_version;
    StartupRestartReason expected;
  };
  static constexpr auto kCases = std::to_array<Case>({
      {"140.0.0.0", "141.0.0.0", StartupRestartReason::kMenuRelaunch},
      {"140.0.10.0", "140.0.10.1", StartupRestartReason::kMenuRelaunch},
      {"141.0.0.0", "141.0.0.0", StartupRestartReason::kOther},
      // Enterprise rollbacks/downgrades also change the binary version.
      {"142.0.0.0", "141.0.0.0", StartupRestartReason::kMenuRelaunch},
      {"", "141.0.0.0", StartupRestartReason::kOther},
      {"not_a_version", "141.0.0.0", StartupRestartReason::kOther},
      {"140.0.0.0", "not_a_version", StartupRestartReason::kOther},
      {"140.0.0.0", "", StartupRestartReason::kOther},
  });

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(testing::Message()
                 << "prev='" << test_case.previous_version << "' curr='"
                 << test_case.current_version << "'");
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = chrome::RestartReason::kMenuRelaunch;
    inputs.current_version = test_case.current_version;
    browser_shutdown::ShutdownSnapshot snapshot;
    snapshot.previous_version = test_case.previous_version;
    snapshot.clean_quit = false;
    inputs.shutdown_snapshot = snapshot;
    EXPECT_EQ(ClassifyStartupRestart(inputs), test_case.expected);
  }
}

TEST(RestartClassifierTest, CrashOverridesAllSignals) {
  ClassifierInputs inputs = MakeBaseInputs();
  inputs.was_last_shutdown_clean = false;
  inputs.restart_reason = chrome::RestartReason::kMenuRelaunch;
  inputs.shutdown_snapshot = MakeUpgradeSnapshot();
  inputs.shutdown_snapshot->is_os_shutdown = true;
  inputs.shutdown_snapshot->clean_quit = true;
  inputs.has_no_startup_window = true;

  EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kCrash);
}

TEST(RestartClassifierTest, TaggedUpdateRestartsAfterUpgrade) {
  struct Case {
    chrome::RestartReason restart_reason;
    StartupRestartReason expected;
    bool no_startup_window;
  };
  static constexpr auto kCases = std::to_array<Case>({
      {chrome::RestartReason::kMenuRelaunch,
       StartupRestartReason::kMenuRelaunch, false},
      {chrome::RestartReason::kSettingsRelaunch,
       StartupRestartReason::kSettingsRelaunch, false},
      {chrome::RestartReason::kScheduledNow,
       StartupRestartReason::kScheduledNow, false},
      {chrome::RestartReason::kScheduledIdle,
       StartupRestartReason::kScheduledIdle, false},
      {chrome::RestartReason::kAdminPrompt, StartupRestartReason::kAdminPrompt,
       false},
      {chrome::RestartReason::kAdminDeadline,
       StartupRestartReason::kAdminDeadline, false},
      // Silent `kLockScreen`, `kZeroWindow`, and `kBackgroundAutoUpdate`
      // relaunches pass `--no-startup-window`, which must not be overridden by
      // `kNonStandardLaunch`.
      {chrome::RestartReason::kLockScreen, StartupRestartReason::kLockScreen,
       true},
      {chrome::RestartReason::kZeroWindow, StartupRestartReason::kZeroWindow,
       true},
      {chrome::RestartReason::kBackgroundAutoUpdate,
       StartupRestartReason::kBackgroundAutoUpdate, true},
      {chrome::RestartReason::kAdvancedProtectionRequired,
       StartupRestartReason::kAdvancedProtectionRequired, false},
      {chrome::RestartReason::kCriticalUpdate,
       StartupRestartReason::kCriticalUpdate, false},
  });

  for (const auto& test_case : kCases) {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = test_case.restart_reason;
    inputs.shutdown_snapshot = MakeUpgradeSnapshot();
    inputs.has_no_startup_window = test_case.no_startup_window;
    EXPECT_EQ(ClassifyStartupRestart(inputs), test_case.expected)
        << static_cast<int>(test_case.restart_reason);
  }
}

TEST(RestartClassifierTest,
     NonUpdateRestartsClassifyWithoutUpgradeAndYieldToHigherPriorities) {
  struct Case {
    chrome::RestartReason restart_reason;
    StartupRestartReason expected;
  };
  static constexpr auto kCases = std::to_array<Case>({
      {chrome::RestartReason::kConfigurationChanged,
       StartupRestartReason::kConfigurationChanged},
      {chrome::RestartReason::kErrorRecovery,
       StartupRestartReason::kErrorRecovery},
      {chrome::RestartReason::kAboutRestartUrl,
       StartupRestartReason::kAboutRestartUrl},
  });

  for (const auto& test_case : kCases) {
    // Same-version restart (no version change).
    {
      ClassifierInputs inputs = MakeBaseInputs();
      inputs.restart_reason = test_case.restart_reason;
      inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
      inputs.shutdown_snapshot->clean_quit = false;
      EXPECT_EQ(ClassifyStartupRestart(inputs), test_case.expected)
          << static_cast<int>(test_case.restart_reason);
    }

    // Version changed across a non-update restart.
    {
      ClassifierInputs inputs = MakeBaseInputs();
      inputs.restart_reason = test_case.restart_reason;
      inputs.shutdown_snapshot = MakeUpgradeSnapshot();
      EXPECT_EQ(ClassifyStartupRestart(inputs), test_case.expected)
          << static_cast<int>(test_case.restart_reason);
    }

    // Crash overrides non-update restart.
    {
      ClassifierInputs inputs = MakeBaseInputs();
      inputs.was_last_shutdown_clean = false;
      inputs.restart_reason = test_case.restart_reason;
      inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
      inputs.shutdown_snapshot->clean_quit = false;
      EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kCrash)
          << static_cast<int>(test_case.restart_reason);
    }

    // Non-standard launch overrides non-update restart.
    {
      ClassifierInputs inputs = MakeBaseInputs();
      inputs.restart_reason = test_case.restart_reason;
      inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
      inputs.shutdown_snapshot->clean_quit = false;
      inputs.has_no_startup_window = true;
      EXPECT_EQ(ClassifyStartupRestart(inputs),
                StartupRestartReason::kNonStandardLaunch)
          << static_cast<int>(test_case.restart_reason);
    }

    // OS shutdown takes precedence over a non-update restart tag.
    {
      ClassifierInputs inputs = MakeBaseInputs();
      inputs.restart_reason = test_case.restart_reason;
      inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
      EXPECT_EQ(ClassifyStartupRestart(inputs),
                StartupRestartReason::kOsManualReopen)
          << static_cast<int>(test_case.restart_reason);
    }
  }
}

TEST(RestartClassifierTest,
     ChromeOsOnlyAndOutOfRangeRestartReasonsClassifyAsOther) {
  for (chrome::RestartReason reason : {
           chrome::RestartReason::kUpdateRecommendedDialog,
           chrome::RestartReason::kChromeOsUpdateNotification,
           static_cast<chrome::RestartReason>(99),
       }) {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = reason;
    inputs.shutdown_snapshot = MakeUpgradeSnapshot();
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kOther)
        << static_cast<int>(reason);
  }
}

TEST(RestartClassifierTest,
     NonStandardSwitchesOverrideTaggedUpdateExceptSilentNoStartupWindow) {
  // Non-silent tagged update restarts with --no-startup-window still classify
  // as NonStandardLaunch.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = chrome::RestartReason::kMenuRelaunch;
    inputs.shutdown_snapshot = MakeUpgradeSnapshot();
    inputs.has_no_startup_window = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }

  // Other non-standard switches (app, non-browser/private, positional args)
  // override even silent tagged update restarts.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = chrome::RestartReason::kLockScreen;
    inputs.shutdown_snapshot = MakeUpgradeSnapshot();
    inputs.has_non_standard_launch_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = chrome::RestartReason::kMenuRelaunch;
    inputs.shutdown_snapshot = MakeUpgradeSnapshot();
    inputs.has_app_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = chrome::RestartReason::kMenuRelaunch;
    inputs.shutdown_snapshot = MakeUpgradeSnapshot();
    inputs.has_positional_args = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }
}

TEST(RestartClassifierTest, PendingUpdateWithoutUpgradeFallsBackAppropriately) {
  // Without OS shutdown, a failed binary swap / same-version restart is Other,
  // including silent restarts launched with --no-startup-window.
  for (chrome::RestartReason reason : {
           chrome::RestartReason::kMenuRelaunch,
           chrome::RestartReason::kAdvancedProtectionRequired,
           chrome::RestartReason::kCriticalUpdate,
       }) {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = reason;
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.shutdown_snapshot->clean_quit = false;
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kOther)
        << static_cast<int>(reason);
  }
  for (chrome::RestartReason reason : {
           chrome::RestartReason::kLockScreen,
           chrome::RestartReason::kZeroWindow,
           chrome::RestartReason::kBackgroundAutoUpdate,
       }) {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = reason;
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.shutdown_snapshot->clean_quit = false;
    inputs.has_no_startup_window = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kOther)
        << static_cast<int>(reason);
  }

  // With OS shutdown (e.g., SessionEnding interrupted a pending update
  // restart), classification falls through to OS auto-relaunch / OS manual
  // reopen.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = chrome::RestartReason::kMenuRelaunch;
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    inputs.is_windows_auto_relaunch = true;
    inputs.has_restore_last_session_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kOsAutoRelaunch);
  }
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = chrome::RestartReason::kAdminDeadline;
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kOsManualReopen);
  }

  // Partial state with both OS shutdown and a version change still yields to
  // OS restart classification (and does not bypass `--no-startup-window`).
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = chrome::RestartReason::kMenuRelaunch;
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    inputs.shutdown_snapshot->previous_version = kOldVersion;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kOsManualReopen);
  }
  for (chrome::RestartReason reason : {
           chrome::RestartReason::kLockScreen,
           chrome::RestartReason::kZeroWindow,
           chrome::RestartReason::kBackgroundAutoUpdate,
       }) {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = reason;
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    inputs.shutdown_snapshot->previous_version = kOldVersion;
    inputs.has_no_startup_window = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch)
        << static_cast<int>(reason);
  }

  // Silent restart tags paired with OS shutdown without a version change must
  // not bypass `--no-startup-window` non-standard launch classification.
  for (chrome::RestartReason reason : {
           chrome::RestartReason::kLockScreen,
           chrome::RestartReason::kZeroWindow,
           chrome::RestartReason::kBackgroundAutoUpdate,
       }) {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.restart_reason = reason;
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    inputs.has_no_startup_window = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch)
        << static_cast<int>(reason);
  }
}

TEST(RestartClassifierTest, NonStandardLaunches) {
  // Background-tray / --no-startup-window without pending update restart.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.has_no_startup_window = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }

  // PWA / --app or --app-id launch.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.has_app_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }

  // Positional URL/file command-line argument.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.has_positional_args = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }

  // macOS Hidden Login Item without restore state after OS shutdown.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    inputs.was_launched_as_login_or_resume_item = true;
    inputs.was_launched_as_hidden_login_item = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }

  // macOS Login Item without prior OS shutdown.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.was_launched_as_login_or_resume_item = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }

  // macOS Login Item with TALLogoutSavesState == false even after OS shutdown.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    inputs.was_launched_as_login_or_resume_item = true;
    inputs.was_launched_as_login_item_restore_state = false;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }

  // macOS Login Item restore state without OS shutdown.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.was_launched_as_login_or_resume_item = true;
    inputs.was_launched_as_login_item_restore_state = true;
    inputs.has_restore_last_session_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kNonStandardLaunch);
  }
}

TEST(RestartClassifierTest, OsAutoRelaunch) {
  // Windows auto-relaunch requires is_os_shutdown == true (even if timestamp
  // is missing or > 24h).
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(base::Time());
    inputs.is_windows_auto_relaunch = true;
    inputs.has_restore_last_session_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kOsAutoRelaunch);
  }

  // An untagged `--restart --restore-last-session` launch without a prior OS
  // shutdown snapshot must not be misclassified as OS auto-relaunch.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.shutdown_snapshot->clean_quit = false;
    inputs.is_windows_auto_relaunch = true;
    inputs.has_restore_last_session_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kOther);
  }

  // macOS Login Item restore state paired with OS shutdown (including when
  // hidden login item is also set, matching `ChromeBrowserMainPartsMac`).
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    inputs.was_launched_as_login_or_resume_item = true;
    inputs.was_launched_as_login_item_restore_state = true;
    inputs.has_restore_last_session_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kOsAutoRelaunch);
  }
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    inputs.was_launched_as_login_item_restore_state = true;
    inputs.was_launched_as_hidden_login_item = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kOsAutoRelaunch);
  }
}

TEST(RestartClassifierTest, OsManualReopen) {
  // Normal reopen after OS shutdown classifies as OsManualReopen regardless of
  // timestamp (downstream survey consumers enforce any recency window).
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kOsManualReopen);
  }
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(base::Time());
    EXPECT_EQ(ClassifyStartupRestart(inputs),
              StartupRestartReason::kOsManualReopen);
  }

  // --restore-last-session without OS auto-relaunch falls through to Other.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeOsShutdownSnapshot(FixedShutdownTime());
    inputs.has_restore_last_session_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kOther);
  }
}

TEST(RestartClassifierTest, BaselineUserQuitAndOther) {
  // Clean quit without --restore-last-session -> UserQuit, including after a
  // passive update where no pending restart tag was recorded.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kUserQuit);
  }
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.shutdown_snapshot->previous_version = kOldVersion;
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kUserQuit);
  }

  // Clean quit with --restore-last-session -> Other.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.has_restore_last_session_switch = true;
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kOther);
  }

  // Missing snapshot (first run) -> Other.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kOther);
  }

  // Un-tagged non-clean-quit without OS shutdown -> Other.
  {
    ClassifierInputs inputs = MakeBaseInputs();
    inputs.shutdown_snapshot = MakeCleanQuitSnapshot();
    inputs.shutdown_snapshot->clean_quit = false;
    EXPECT_EQ(ClassifyStartupRestart(inputs), StartupRestartReason::kOther);
  }
}

}  // namespace
}  // namespace browser_lifetime
