// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/restart_classifier.h"

#include <optional>
#include <string_view>

#include "base/version.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/lifetime/browser_shutdown.h"

namespace browser_lifetime {
namespace {

// Maps a persisted `chrome::RestartReason` intent to the corresponding Desktop
// startup outcome and whether that trigger expects a binary version change.
struct MappedRestartReason {
  // Outcome bucket recorded if the tagged restart succeeds.
  StartupRestartReason reason;
  // True for update triggers that only classify as `reason` when the running
  // browser version differs from the prior shutdown snapshot's version.
  bool requires_update_applied = true;
};

std::optional<MappedRestartReason> MapRestartReason(
    chrome::RestartReason reason) {
  switch (reason) {
    case chrome::RestartReason::kMenuRelaunch:
      return MappedRestartReason{StartupRestartReason::kMenuRelaunch,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kSettingsRelaunch:
      return MappedRestartReason{StartupRestartReason::kSettingsRelaunch,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kScheduledNow:
      return MappedRestartReason{StartupRestartReason::kScheduledNow,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kScheduledIdle:
      return MappedRestartReason{StartupRestartReason::kScheduledIdle,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kAdminPrompt:
      return MappedRestartReason{StartupRestartReason::kAdminPrompt,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kAdminDeadline:
      return MappedRestartReason{StartupRestartReason::kAdminDeadline,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kLockScreen:
      return MappedRestartReason{StartupRestartReason::kLockScreen,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kZeroWindow:
      return MappedRestartReason{StartupRestartReason::kZeroWindow,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kBackgroundAutoUpdate:
      return MappedRestartReason{StartupRestartReason::kBackgroundAutoUpdate,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kAdvancedProtectionRequired:
      return MappedRestartReason{
          StartupRestartReason::kAdvancedProtectionRequired,
          /*requires_update_applied=*/true};
    case chrome::RestartReason::kCriticalUpdate:
      return MappedRestartReason{StartupRestartReason::kCriticalUpdate,
                                 /*requires_update_applied=*/true};
    case chrome::RestartReason::kConfigurationChanged:
      return MappedRestartReason{StartupRestartReason::kConfigurationChanged,
                                 /*requires_update_applied=*/false};
    case chrome::RestartReason::kErrorRecovery:
      return MappedRestartReason{StartupRestartReason::kErrorRecovery,
                                 /*requires_update_applied=*/false};
    case chrome::RestartReason::kAboutRestartUrl:
      return MappedRestartReason{StartupRestartReason::kAboutRestartUrl,
                                 /*requires_update_applied=*/false};
    case chrome::RestartReason::kUpdateRecommendedDialog:
    case chrome::RestartReason::kChromeOsUpdateNotification:
      return std::nullopt;
  }
  // Fallback for corrupted or retired persisted enum values.
  return std::nullopt;
}

// Returns true when both versions parse and differ. Using inequality covers
// both upgrades and enterprise rollbacks/downgrades while still rejecting
// failed same-version swaps.
bool DidVersionChange(std::string_view previous_version,
                      std::string_view current_version) {
  if (previous_version.empty() || current_version.empty()) {
    return false;
  }
  const base::Version prev(previous_version);
  const base::Version curr(current_version);
  if (!prev.IsValid() || !curr.IsValid()) {
    return false;
  }
  return curr != prev;
}

}  // namespace

StartupRestartReason ClassifyStartupRestart(const ClassifierInputs& inputs) {
  // Crash overrides all other restart/shutdown signals.
  if (!inputs.was_last_shutdown_clean) {
    return StartupRestartReason::kCrash;
  }

  const bool was_os_shutdown = inputs.shutdown_snapshot.has_value() &&
                               inputs.shutdown_snapshot->is_os_shutdown;

  const std::optional<MappedRestartReason> mapped_reason =
      inputs.restart_reason.has_value()
          ? MapRestartReason(*inputs.restart_reason)
          : std::nullopt;

  // Silent background update restarts legitimately launch with
  // `--no-startup-window`. Gating on `!was_os_shutdown` ensures a failed
  // silent-update binary swap without an OS shutdown still falls through to
  // `kOther` rather than `kNonStandardLaunch`, whereas an OS-interrupted exit
  // does not bypass `--no-startup-window`.
  const bool allow_no_startup_window =
      !was_os_shutdown && mapped_reason.has_value() &&
      (mapped_reason->reason == StartupRestartReason::kLockScreen ||
       mapped_reason->reason == StartupRestartReason::kZeroWindow ||
       mapped_reason->reason == StartupRestartReason::kBackgroundAutoUpdate);

  // Non-standard launches take precedence over tagged update restarts so app,
  // private, and non-browser launches are separated cleanly, while still
  // allowing `--no-startup-window` for silent background update restarts
  // (`kLockScreen`, `kZeroWindow`, `kBackgroundAutoUpdate`).
  // On macOS, OS Resume sets `was_launched_as_login_item_restore_state`
  // (`TALLogoutSavesState`) and classifies as `kOsAutoRelaunch` after an OS
  // shutdown; `ChromeBrowserMainPartsMac::PreEarlyInitialization()` checks
  // `WasLaunchedAsLoginItemRestoreState()` before
  // `WasLaunchedAsHiddenLoginItem()`, so plain and hidden user Login Items
  // classify as `kNonStandardLaunch` only when `!is_mac_auto_relaunch`.
  const bool is_mac_auto_relaunch =
      was_os_shutdown && inputs.was_launched_as_login_item_restore_state;

  if ((inputs.has_no_startup_window && !allow_no_startup_window) ||
      inputs.has_app_switch || inputs.has_non_standard_launch_switch ||
      inputs.has_positional_args) {
    return StartupRestartReason::kNonStandardLaunch;
  }

  if ((inputs.was_launched_as_login_or_resume_item ||
       inputs.was_launched_as_login_item_restore_state ||
       inputs.was_launched_as_hidden_login_item) &&
      !is_mac_auto_relaunch) {
    return StartupRestartReason::kNonStandardLaunch;
  }

  // Tagged restarts (update triggers require a version change; non-update
  // triggers classify directly). Yield when `was_os_shutdown` is true so
  // partial state across an interrupted exit falls through to OS-restart
  // classification.
  if (!was_os_shutdown && mapped_reason.has_value()) {
    if (!mapped_reason->requires_update_applied) {
      return mapped_reason->reason;
    }
    const bool version_changed =
        inputs.shutdown_snapshot.has_value() &&
        DidVersionChange(inputs.shutdown_snapshot->previous_version,
                         inputs.current_version);
    return version_changed ? mapped_reason->reason
                           : StartupRestartReason::kOther;
  }

  // OS auto-relaunch (Windows restart manager / macOS login-item restore).
  if (is_mac_auto_relaunch ||
      (was_os_shutdown && inputs.is_windows_auto_relaunch)) {
    return StartupRestartReason::kOsAutoRelaunch;
  }

  // OS manual reopen (downstream consumers apply any recency window).
  // Exclude `--restore-last-session`, which indicates a programmatic or
  // internal relaunch rather than a manual user open (falls through to
  // `kOther`).
  if (was_os_shutdown && !inputs.has_restore_last_session_switch) {
    return StartupRestartReason::kOsManualReopen;
  }

  // Baseline clean user quit followed by normal startup (excluding
  // `--restore-last-session`, which indicates a programmatic or internal
  // relaunch and falls through to `kOther`).
  if (inputs.shutdown_snapshot.has_value() &&
      inputs.shutdown_snapshot->clean_quit &&
      !inputs.has_restore_last_session_switch) {
    return StartupRestartReason::kUserQuit;
  }

  // Everything else (first run, missing snapshot, failed update swap, etc.).
  return StartupRestartReason::kOther;
}

}  // namespace browser_lifetime
