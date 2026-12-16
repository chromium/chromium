// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LIFETIME_RESTART_CLASSIFIER_H_
#define CHROME_BROWSER_LIFETIME_RESTART_CLASSIFIER_H_

#include <optional>
#include <string>

#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/lifetime/browser_shutdown.h"

class PrefService;

namespace base {
class CommandLine;
}  // namespace base

namespace browser_lifetime {

// Histogram recording why each Desktop browser process started.
inline constexpr char kStartupRestartReasonHistogram[] =
    "Startup.RestartReason";

// Classified reason for a Desktop (Windows, macOS, Linux) browser startup.
// Distinct from `chrome::RestartReason`: `chrome::RestartReason` is the
// cross-platform intent passed to `AttemptRestart*()` before exit, whereas
// `StartupRestartReason` is the Desktop-only startup outcome UMA enum that
// combines those triggers with crash, OS-restart, normal-quit, non-standard
// launch, and fallback outcomes.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(StartupRestartReason)
enum class StartupRestartReason {
  kOther = 0,
  kMenuRelaunch = 1,
  kSettingsRelaunch = 2,
  kScheduledNow = 3,
  kScheduledIdle = 4,
  kAdminPrompt = 5,
  kAdminDeadline = 6,
  kLockScreen = 7,
  kZeroWindow = 8,
  kBackgroundAutoUpdate = 9,
  kAdvancedProtectionRequired = 10,
  kCriticalUpdate = 11,
  kConfigurationChanged = 12,
  kErrorRecovery = 13,
  kAboutRestartUrl = 14,
  kOsAutoRelaunch = 15,
  kOsManualReopen = 16,
  kUserQuit = 17,
  kCrash = 18,
  kNonStandardLaunch = 19,
  kMaxValue = kNonStandardLaunch,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/startup/enums.xml:StartupRestartReason)

// Pure inputs for deterministic cross-platform classification and testing.
struct ClassifierInputs {
  std::optional<chrome::RestartReason> restart_reason;
  std::optional<browser_shutdown::ShutdownSnapshot> shutdown_snapshot;
  std::string current_version;

  bool was_last_shutdown_clean = true;
  bool has_no_startup_window = false;
  bool has_app_switch = false;
  bool has_non_standard_launch_switch = false;
  bool has_positional_args = false;
  bool has_restore_last_session_switch = false;

  // Platform OS relaunch indicators (injectable in tests).
  bool is_windows_auto_relaunch = false;
  bool was_launched_as_login_or_resume_item = false;
  bool was_launched_as_login_item_restore_state = false;
};

// Classifies a Desktop browser startup into a single mutually exclusive
// `StartupRestartReason` from previous-session metadata and current-launch
// indicators in `inputs`.
//
// Precedence:
// - Crashes (`!was_last_shutdown_clean`) override all other signals.
// - Non-standard launches (apps, positional args, private/non-browser switches,
//   macOS user Login Items, and `--no-startup-window` outside silent background
//   update restarts) precede tagged restarts.
// - Tagged update restarts require a version change between the previous
//   snapshot and `current_version`; tagged non-update restarts classify
//   directly. Both yield if the previous session ended in an OS shutdown.
// - OS auto-relaunch and manual post-OS-shutdown reopen precede clean user
//   quits.
// - Everything else falls back to `kOther`.
StartupRestartReason ClassifyStartupRestart(const ClassifierInputs& inputs);

// Classifies the current Desktop startup before profiles load and emits the
// result to `Startup.RestartReason`. Skips classification without consuming
// prefs or logging UMA when headless mode is active. When
// `features::kRecordStartupRestartReason` is disabled, clears any stale
// `prefs::kPendingRestartReason` and `prefs::kShutdownSnapshot` entries without
// logging UMA. Otherwise reads and clears both prefs (leaving
// `prefs::kWasRestarted` untouched), classifies the startup using
// `was_last_shutdown_clean` and the persisted shutdown state, and logs UMA.
void ClassifyAndRecordStartupRestart(PrefService& local_state,
                                     const base::CommandLine& command_line,
                                     bool was_last_shutdown_clean);

}  // namespace browser_lifetime

#endif  // CHROME_BROWSER_LIFETIME_RESTART_CLASSIFIER_H_
